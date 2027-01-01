#include "TraceOps.h"

#include "core/Palette.h"
#include "render/Renderer.h"

#include <QColor>
#include <QObject>
#include <QPainter>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <utility>

namespace wp::trace {
bool available(const Document &doc)
{
    const auto *l = doc.currentLayer();
    return l && l->isDrawingLayer() && !l->selectionStore && !doc.editingMask()
        && !doc.currentSubLayer() && doc.canEditCurrentLayer() && !l->drawings.empty();
}

std::shared_ptr<Job> capture(Document &doc, Settings settings, bool preview)
{
    if (!available(doc) || (settings.scope == Scope::Selection && !doc.hasSelection()))
        return { };
    auto job = std::make_shared<Job>();
    job->settings = settings;
    job->settings.options.separate = settings.colours == Colours::Separate;
    auto *l = doc.currentLayer();
    job->source = l->uid;
    job->exposure = l->exposure;
    job->serial = doc.editSerial();
    job->frame = doc.currentFrame();
    job->colour = doc.currentColor();
    job->toStage = l->worldTransform(job->frame);
    if (settings.scope == Scope::Selection)
        job->selection = doc.selection();
    auto add = [&](const Drawing &d) {
        Input in { d.name, d.pivot };
        for (int i = 0; i < kArtLayerCount; ++i)
            in.bitmaps[i] = d.art[i].bitmap;
        job->inputs.push_back(std::move(in));
    };
    if (preview)
        job->palettes = doc.scene().palettes;
    if (settings.scope == Scope::All && !preview) {
        for (const auto &[name, d] : l->drawings)
            add(d);
    } else if (const auto *d = doc.currentDrawing())
        add(*d);
    return job;
}

namespace {
    struct Delivery {
        Job &job;
        const Input &input;
        int slot;
        const BitmapCanvas &bitmap;
    };

    std::int32_t deliver(void *context, std::uint32_t kind, std::uint32_t argb,
        const WpTracePoint *p, std::size_t count) noexcept
    {
        try {
            auto &[job, input, slot, bitmap] = *static_cast<Delivery *>(context);
            if (job.cancelled || !count)
                return 0;
            const auto &settings = job.settings;
            const auto colour = settings.colours == Colours::Current
                ? job.colour
                : freeColor(QColor::fromRgba(argb));
            auto &layer = job.layers[settings.colours == Colours::Separate ? argb : 0];
            if (job.layers.size() > 128)
                return 0;
            if (!layer) {
                layer = std::make_unique<Layer>();
                layer->artMode.fill(ArtMode::Vector);
            }
            auto &drawing = layer->drawings[input.name];
            drawing.name = input.name;
            drawing.pivot = input.pivot;
            auto &art = drawing.art[slot];
            auto at = [&](std::size_t i) { return bitmap.toLocal({ p[i].x, p[i].y }); };
            if (kind >= 2) {
                if (kind == 2) {
                    FillRegion fill;
                    fill.uid = newUid();
                    fill.color = colour;
                    art.fills.append(fill);
                }
                auto &path = art.fills.last().path;
                path.moveTo(at(0));
                for (std::size_t i = 1; i + 2 < count; i += 3)
                    path.cubicTo(at(i), at(i + 1), at(i + 2));
                path.closeSubpath();
            } else {
                VectorStroke s;
                s.uid = newUid();
                s.color = colour;
                s.closed = kind == 1;
                s.smooth = settings.options.smooth > 0;
                float width = p[0].width;
                for (std::size_t i = 1; i < count; ++i)
                    width = std::max(width, p[i].width);
                // A smooth spline across a right angle overshoots both legs.
                for (std::size_t i = 1; i + 1 < count; ++i) {
                    const auto a = at(i) - at(i - 1);
                    const auto b = at(i + 1) - at(i);
                    if (QPointF::dotProduct(a, b) <= 0)
                        s.smooth = false;
                }
                s.width = float(width * bitmap.scale);
                s.points.reserve(qsizetype(count));
                for (std::size_t i = 0; i < count; ++i)
                    s.points.append(
                        StrokePoint { at(i), settings.even ? 1.f : p[i].width / width });
                art.strokes.append(std::move(s));
            }
            return 1;
        } catch (...) {
            return 0;
        }
    }
}

bool Job::run()
{
    for (const auto &input : inputs) {
        for (int slot = 0; slot < kArtLayerCount; ++slot) {
            if (cancelled)
                return false;
            const auto &b = input.bitmaps[slot];
            if (b.isNull())
                continue;
            if (!(b.scale > 0) || !std::isfinite(b.scale) || !std::isfinite(b.origin.x())
                || !std::isfinite(b.origin.y())
                || qint64(b.image.width()) * b.image.height() > 40000000)
                return false;
            QImage rgba = b.image.convertToFormat(QImage::Format_RGBA8888_Premultiplied);
            if (rgba.isNull())
                return false;
            if (!selection.isEmpty()) {
                // Keep a scan opaque so the engine can still estimate paper.
                bool paper = true;
                for (int y = 0; paper && y < rgba.height(); ++y) {
                    const auto *row = rgba.constScanLine(y);
                    for (int x = 0; x < rgba.width(); ++x)
                        if (row[x * 4 + 3] != 255) {
                            paper = false;
                            break;
                        }
                }
                for (int y = 0; y < rgba.height(); ++y) {
                    if (cancelled)
                        return false;
                    auto *row = rgba.scanLine(y);
                    for (int x = 0; x < rgba.width(); ++x) {
                        if (selection.valueAt(toStage.map(b.toLocal({ x + 0.5, y + 0.5 }))) < 128)
                            std::fill_n(row + x * 4, 4, paper ? 255 : 0);
                    }
                }
            }
            Delivery sink { *this, input, slot, b };
            if (wp_trace_rgba(rgba.constBits(), std::size_t(rgba.sizeInBytes()), rgba.width(),
                    rgba.height(), &settings.options, &sink, deliver)
                != 1)
                return false;
        }
        ++done;
    }
    if (cancelled || layers.empty())
        return false;
    if (!previewSize.isEmpty()) {
        preview = QImage(previewSize, QImage::Format_ARGB32_Premultiplied);
        preview.fill(Qt::transparent);
        QPainter painter(&preview);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setTransform(toStage * toView);
        for (const auto &[key, l] : layers)
            for (const auto &art : l->drawings.begin()->second.art)
                Renderer::drawArt(painter, art, palettes);
    }
    for (auto &[key, layer] : layers) {
        layer->exposure = exposure;
        for (auto &name : layer->exposure)
            if (!layer->drawings.contains(name))
                name.clear();
    }
    ready = true;
    return true;
}

bool Job::apply(Document &doc)
{
    const auto *l = doc.currentLayer();
    if (!ready || cancelled || !available(doc) || l->uid != source || doc.editSerial() != serial
        || doc.currentFrame() != frame || !l->parent)
        return false;
    ready = false;
    const auto title = QObject::tr("Turn into Vector Lines");
    const auto parent = l->parent->uid;
    const int index = l->indexInParent();
    doc.beginMacro(title);
    doc.modifyLayer(source, title, [](Layer &original) { original.visible = false; });
    for (auto &[key, layer] : layers) {
        layer->name = key ? QObject::tr("%1 – %2").arg(l->name, QColor::fromRgba(key).name())
                          : QObject::tr("%1 – Vector").arg(l->name);
        layer->transform = l->transform;
        layer->playback = l->playback;
        doc.insertLayer(std::move(layer), parent, index, title);
    }
    doc.endMacro();
    return true;
}
}
