#include "tools/comic/CloneTool.h"

#include "app/Theme.h"
#include "canvas/CanvasView.h"
#include "core/Document.h"
#include "core/Scene.h"
#include "render/Renderer.h"
#include "tools/ToolRegistry.h"
#include "widgets/OptionsForm.h"

#include <QLineF>
#include <QPainter>
#include <QSettings>

#include <algorithm>
#include <array>
#include <cmath>

namespace wp {

WP_REGISTER_TOOL(CloneTool)

void CloneTool::setBrushSize(double size)
{
    m_settings.size = std::clamp(size, 1.0, brushSizeMaximum());
    requestRepaint();
    emit optionsChanged();
}

void CloneTool::setBrushOpacity(double v)
{
    m_settings.opacity = std::clamp(v, 0.01, 1.0);
    emit optionsChanged();
}

void CloneTool::activate() { }

void CloneTool::deactivate()
{
    cancel();
}

void CloneTool::setSource(const QPointF &stage)
{
    m_source = stage;
    m_offset.reset();
    requestRepaint();
}

QRgb CloneTool::sample(const QPointF &local) const
{
    if (m_before.isNull())
        return 0;
    const QPointF at = m_before.toPixel(m_beforeFromLocal.map(local));
    const int x = int(std::floor(at.x())), y = int(std::floor(at.y()));
    if (!m_before.image.rect().contains(x, y))
        return 0;
    return reinterpret_cast<const QRgb *>(m_before.image.constScanLine(y))[x];
}

void CloneTool::press(const ToolEvent &e)
{
    if (e.button != Qt::LeftButton || !document() || m_drawing)
        return;
    m_pen = e.stagePos;
    if ((e.modifiers & Qt::AltModifier) || !m_source) {
        setSource(e.stagePos);
        showMessage(tr("Copying from here. Now paint somewhere else."));
        return;
    }
    m_edit.setDocument(document());
    QString error;
    if (!m_edit.begin(&error)) {
        showMessage(error);
        return;
    }
    if (m_edit.artMode() != ArtMode::Bitmap) {
        m_edit.cancel();
        showMessage(tr("The clone stamp works on raster layers."));
        return;
    }
    if (!m_offset)
        m_offset = *m_source - e.stagePos;
    const BitmapCanvas &bitmap = m_edit.art().bitmap;
    const double pixel = bitmap.isNull() ? 1.0 : bitmap.scale;
    const QPointF shift = m_edit.toLocal(e.stagePos + *m_offset) - m_edit.toLocal(e.stagePos);
    // Whole pixels, so that what is copied stays as sharp as it was.
    m_shift = { std::round(shift.x() / pixel) * pixel, std::round(shift.y() / pixel) * pixel };
    m_beforeFromLocal = {};
    if (m_settings.allLayers) {
        const Scene &scene = document()->scene();
        const QRectF frame = scene.cameraRect();
        m_before = {};
        m_before.image = QImage(frame.size().toSize(), QImage::Format_ARGB32_Premultiplied);
        m_before.image.fill(Qt::transparent);
        m_before.origin = frame.topLeft();
        QPainter p(&m_before.image);
        p.translate(-frame.topLeft());
        Renderer::Options options;
        options.output = true;
        Renderer::drawStage(p, scene, document()->currentFrame(), options);
        p.end();
        m_beforeFromLocal = m_edit.localToStage();
    } else {
        m_before = bitmap;
        if (!m_before.image.isNull() && m_before.image.format() != QImage::Format_ARGB32_Premultiplied)
            m_before.image = m_before.image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    }
    m_covered.clear();
    m_drawing = true;
    m_edit.trackWrites();
    m_last = e.stagePos;
    dab(e.stagePos, e.pressure);
}

void CloneTool::move(const ToolEvent &e)
{
    m_pen = e.stagePos;
    if (!m_drawing) {
        requestRepaint();
        return;
    }
    const double step = std::max(1.0, m_settings.size * 0.15);
    const double length = QLineF(m_last, e.stagePos).length();
    const int dabs = int(length / step);
    const QPointF from = m_last;
    for (int i = 1; i <= dabs; ++i) {
        m_last = from + (e.stagePos - from) * (i * step / length);
        dab(m_last, e.pressure);
    }
    requestRepaint();
}

void CloneTool::dab(const QPointF &stage, float pressure)
{
    const double scale = std::max(1e-6, m_edit.stageScale());
    const double radius = std::max(0.5, m_settings.size / 2 * std::clamp(double(pressure), 0.1, 1.0) / scale);
    const QPointF centre = m_edit.toLocal(stage);
    const QRectF area(centre - QPointF(radius, radius), QSizeF(2 * radius, 2 * radius));
    BitmapCanvas &bitmap = m_edit.art().bitmap;
    if (!bitmap.ensureCovers(area.adjusted(-2, -2, 2, 2)))
        return;
    if (bitmap.image.format() != QImage::Format_ARGB32_Premultiplied)
        bitmap.image = bitmap.image.convertToFormat(QImage::Format_ARGB32_Premultiplied);

    // Healing: how much lighter or more coloured it is around here than
    // around the place copied from.
    std::array<double, 3> tone { 0, 0, 0 };
    if (m_settings.heal) {
        std::array<double, 4> here { 0, 0, 0, 0 }, there { 0, 0, 0, 0 };
        const auto add = [](std::array<double, 4> &sum, QRgb c) {
            sum[0] += qRed(c);
            sum[1] += qGreen(c);
            sum[2] += qBlue(c);
            sum[3] += qAlpha(c);
        };
        const QPointF shift = m_shift;
        for (int ring = 0; ring < 2; ++ring)
            for (int i = 0; i < 32; ++i) {
                const double a = i * 6.283185307179586 / 32;
                const QPointF at = centre + QPointF(std::cos(a), std::sin(a)) * radius * (1.15 + ring * 0.3);
                const BitmapCanvas &from = m_before;
                const QPointF own = from.isNull() ? QPointF() : from.toPixel(m_beforeFromLocal.map(at));
                if (from.image.rect().contains(int(std::floor(own.x())), int(std::floor(own.y()))))
                    add(here, sample(at));
                add(there, sample(at + shift));
            }
        if (here[3] > 0 && there[3] > 0)
            for (int c = 0; c < 3; ++c)
                tone[size_t(c)] = here[size_t(c)] / here[3] - there[size_t(c)] / there[3];
    }

    const QPointF first = bitmap.toPixel(area.topLeft()), last = bitmap.toPixel(area.bottomRight());
    const QRect pixels = QRect(QPoint(int(std::floor(first.x())), int(std::floor(first.y()))),
        QPoint(int(std::ceil(last.x())), int(std::ceil(last.y()))))
                             .intersected(bitmap.image.rect());
    // Pixels are remembered by where they are in the drawing, which stays when
    // the picture grows.
    const int baseX = int(std::llround(bitmap.origin.x() / bitmap.scale));
    const int baseY = int(std::llround(bitmap.origin.y() / bitmap.scale));
    const double hard = std::clamp(m_settings.hardness, 0.0, 0.99);
    for (int y = pixels.top(); y <= pixels.bottom(); ++y) {
        QRgb *row = reinterpret_cast<QRgb *>(bitmap.image.scanLine(y));
        for (int x = pixels.left(); x <= pixels.right(); ++x) {
            const QPointF local = bitmap.toLocal(QPointF(x + 0.5, y + 0.5));
            const double r = std::hypot(local.x() - centre.x(), local.y() - centre.y()) / radius;
            if (r >= 1)
                continue;
            const double t = r <= hard ? 0.0 : (r - hard) / (1 - hard);
            const float cover = float(1 - t * t * (3 - 2 * t));
            const int gx = baseX + x, gy = baseY + y;
            const int tx = int(std::floor(double(gx) / kTile)), ty = int(std::floor(double(gy) / kTile));
            std::vector<float> &tile = m_covered[(quint64(quint32(tx)) << 32) | quint32(ty)];
            if (tile.empty())
                tile.assign(kTile * kTile, 0.0f);
            float &had = tile[size_t((gy - ty * kTile) * kTile + gx - tx * kTile)];
            if (cover <= had)
                continue;
            const double a = cover * m_settings.opacity, b = had * m_settings.opacity;
            had = cover;
            // From what is there after earlier dabs to what this one gives.
            const double part = b >= 0.999 ? 0 : (a - b) / (1 - b);
            QRgb from = sample(local + m_shift);
            if (m_settings.heal && qAlpha(from)) {
                const int alpha = qAlpha(from);
                const auto shifted = [&](int v, double by) {
                    return std::clamp(int(v + by * alpha + 0.5), 0, alpha);
                };
                from = qRgba(shifted(qRed(from), tone[0]), shifted(qGreen(from), tone[1]),
                    shifted(qBlue(from), tone[2]), alpha);
            }
            const QRgb was = row[x];
            const auto mix = [part](int p, int q) { return int(p + (q - p) * part + 0.5); };
            row[x] = qRgba(mix(qRed(was), qRed(from)), mix(qGreen(was), qGreen(from)), mix(qBlue(was), qBlue(from)),
                mix(qAlpha(was), qAlpha(from)));
        }
    }
    m_edit.wrote(area.adjusted(-2, -2, 2, 2));
    m_edit.touch(area.adjusted(-2, -2, 2, 2));
}

void CloneTool::release(const ToolEvent &e)
{
    if (!m_drawing)
        return;
    move(e);
    m_drawing = false;
    m_edit.commit(m_settings.heal ? tr("Healing") : tr("Clone Stamp"));
    m_before = {};
    m_covered.clear();
    requestRepaint();
}

void CloneTool::cancel()
{
    if (!m_drawing)
        return;
    m_drawing = false;
    m_edit.cancel();
    m_before = {};
    m_covered.clear();
    requestRepaint();
}

void CloneTool::paintOverlay(QPainter &p, const CanvasView &view)
{
    if (!m_source)
        return;
    // While painting the cross follows along; between strokes it rests.
    const QPointF at = view.mapToView(m_drawing && m_offset ? m_last + *m_offset : *m_source);
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    for (const auto &[colour, width] : { std::pair { QColor(Qt::white), 3.0 }, { Theme::colors().accent, 1.5 } }) {
        p.setPen(QPen(colour, width));
        p.drawLine(at - QPointF(8, 0), at + QPointF(8, 0));
        p.drawLine(at - QPointF(0, 8), at + QPointF(0, 8));
    }
    p.restore();
}

QWidget *CloneTool::createOptionsWidget(QWidget *parent)
{
    auto *f = new OptionsForm(parent);
    f->addButtonRow(tr("Mode"), { tr("Copy"), tr("Heal") }, m_settings.heal ? 1 : 0,
        [this](int i) { m_settings.heal = i == 1; });
    f->addSlider(tr("Size"), 1, brushSizeMaximum(), m_settings.size, 0, [this](double v) { setBrushSize(v); },
        tr(" px"));
    f->addSlider(tr("Hardness"), 0, 100, m_settings.hardness * 100, 0,
        [this](double v) { m_settings.hardness = v / 100; }, tr(" %"));
    f->addSlider(tr("Opacity"), 1, 100, m_settings.opacity * 100, 0,
        [this](double v) { m_settings.opacity = v / 100; }, tr(" %"));
    f->addButtonRow(tr("Copy from"), { tr("This layer"), tr("All layers") }, m_settings.allLayers ? 1 : 0,
        [this](int i) { m_settings.allLayers = i == 1; });
    f->addNote(tr("Alt-click where to copy from, then paint. Heal takes on the colour of where you paint."));
    f->addStretch();
    return f;
}

void CloneTool::saveSettings(QSettings &s) const
{
    s.setValue("size", m_settings.size);
    s.setValue("hardness", m_settings.hardness);
    s.setValue("opacity", m_settings.opacity);
    s.setValue("heal", m_settings.heal);
    s.setValue("allLayers", m_settings.allLayers);
}

void CloneTool::loadSettings(QSettings &s)
{
    m_settings.size = std::clamp(s.value("size", m_settings.size).toDouble(), 1.0, 500.0);
    m_settings.hardness = std::clamp(s.value("hardness", m_settings.hardness).toDouble(), 0.0, 1.0);
    m_settings.opacity = std::clamp(s.value("opacity", m_settings.opacity).toDouble(), 0.01, 1.0);
    m_settings.heal = s.value("heal", false).toBool();
    m_settings.allLayers = s.value("allLayers", false).toBool();
}

} // namespace wp
