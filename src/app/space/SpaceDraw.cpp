#include "app/space/SpaceDraw.h"

#include "app/CommandRegistry.h"
#include "app/MainWindow.h"
#include "app/StatusTask.h"
#include "app/space/SpaceDoc.h"
#include "core/Document.h"
#include "core/Scene.h"
#include "tools/ToolManager.h"

#include <QCoreApplication>
#include <QPainter>
#include <QPointer>
#include <QThread>

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace wp::space {

namespace {

    QString say(const char *text) { return QCoreApplication::translate("wp::Space", text); }

    struct Line {
        QVector<QPointF> points;
        QVector<float> widths;
    };

    // What the engine gives, in pixels of the camera frame.
    struct Passes {
        QImage flat, shade, shadow;
        QVector<Line> lines;
        QColor ink;
        QString error;
    };

    // Smooths the outline of the marked pixels of one region (on the objects,
    // or on the floor): the shadow's border follows the steps of its map, and a
    // painted shadow should not. Blurred, then cut again with a narrow ramp.
    void smoothRegion(const QImage &from, const QImage &flat, bool onObjects, QImage &to)
    {
        const int w = from.width(), h = from.height();
        const auto inside = [&](int x, int y) {
            return (qAlpha(reinterpret_cast<const QRgb *>(flat.constScanLine(y))[x]) > 0) == onObjects;
        };
        int left = w, top = h, right = -1, bottom = -1;
        for (int y = 0; y < h; ++y) {
            const QRgb *row = reinterpret_cast<const QRgb *>(from.constScanLine(y));
            for (int x = 0; x < w; ++x)
                if (qAlpha(row[x]) && inside(x, y)) {
                    left = std::min(left, x);
                    right = std::max(right, x);
                    top = std::min(top, y);
                    bottom = std::max(bottom, y);
                }
        }
        if (right < 0)
            return;
        constexpr int kReach = 3, kPasses = 2, kMargin = kReach * kPasses;
        left = std::max(0, left - kMargin);
        top = std::max(0, top - kMargin);
        const int bw = std::min(w - 1, right + kMargin) - left + 1;
        const int bh = std::min(h - 1, bottom + kMargin) - top + 1;
        // Coverage and the four channels of the marked pixels.
        std::vector<std::array<float, 5>> values(size_t(bw) * bh), line(size_t(std::max(bw, bh)));
        for (int y = 0; y < bh; ++y) {
            const QRgb *row = reinterpret_cast<const QRgb *>(from.constScanLine(y + top)) + left;
            for (int x = 0; x < bw; ++x) {
                const QRgb c = row[x];
                if (qAlpha(c) && inside(x + left, y + top))
                    values[size_t(y) * bw + x] = { 1.0f, float(qRed(c)), float(qGreen(c)), float(qBlue(c)), float(qAlpha(c)) };
            }
        }
        const auto blur = [&](size_t start, size_t step, int count) {
            std::array<float, 5> sum {};
            const auto at = [&](int i) { return values[start + step * size_t(std::clamp(i, 0, count - 1))]; };
            for (int i = -kReach; i <= kReach; ++i)
                for (int k = 0; k < 5; ++k)
                    sum[k] += at(i)[k];
            for (int i = 0; i < count; ++i) {
                for (int k = 0; k < 5; ++k)
                    line[i][k] = sum[k] / (2 * kReach + 1);
                const auto in = at(i + kReach + 1), out = at(i - kReach);
                for (int k = 0; k < 5; ++k)
                    sum[k] += in[k] - out[k];
            }
            for (int i = 0; i < count; ++i)
                values[start + step * size_t(i)] = line[i];
        };
        for (int pass = 0; pass < kPasses; ++pass) {
            for (int y = 0; y < bh; ++y)
                blur(size_t(y) * bw, 1, bw);
            for (int x = 0; x < bw; ++x)
                blur(size_t(x), size_t(bw), bh);
        }
        for (int y = 0; y < bh; ++y) {
            QRgb *row = reinterpret_cast<QRgb *>(to.scanLine(y + top)) + left;
            for (int x = 0; x < bw; ++x) {
                const auto &v = values[size_t(y) * bw + x];
                if (v[0] < 0.4f || !inside(x + left, y + top))
                    continue;
                const float t = std::min(1.0f, (v[0] - 0.4f) / 0.2f);
                const float k = t * t * (3 - 2 * t) / v[0];
                row[x] = qRgba(qRound(v[1] * k), qRound(v[2] * k), qRound(v[3] * k), qRound(v[4] * k));
            }
        }
    }

    Passes compute(const Scene3D &space, const QSize &frame)
    {
        Passes out;
        const WpSpaceView view = frameView(frame);
        WpSpaceImages images {};
        QImage *pictures[3] = { &out.flat, &out.shade, &out.shadow };
        for (QImage *p : pictures) {
            *p = QImage(view.width, view.height, QImage::Format_ARGB32_Premultiplied);
            if (p->isNull()) {
                out.error = say("There is not enough memory for this.");
                return out;
            }
        }
        images.flat = reinterpret_cast<uint32_t *>(out.flat.bits());
        images.shade = reinterpret_cast<uint32_t *>(out.shade.bits());
        images.shadow = reinterpret_cast<uint32_t *>(out.shadow.bits());
        WpError why {};
        if (!wp_space_render(space.handle(), &view, "", &images, &why)) {
            out.error = QString::fromUtf8(why.text);
            return out;
        }
        if (WpLines *lines = wp_space_lines(space.handle(), &view, "", &why)) {
            for (uint32_t i = 0; i < wp_lines_count(lines); ++i) {
                WpLine l {};
                wp_lines_get(lines, i, &l);
                Line line;
                for (uint32_t k = 0; k < l.count; ++k) {
                    line.points << QPointF(l.points[2 * k], l.points[2 * k + 1]);
                    line.widths << l.widths[k];
                }
                if (line.points.size() > 1)
                    out.lines << line;
            }
            wp_lines_free(lines);
        }
        const int ink = outline(space).value(QLatin1String("env")).toObject().value(QLatin1String("line")).toObject().value(QLatin1String("color")).toInt();
        out.ink = QColor((ink >> 16) & 255, (ink >> 8) & 255, ink & 255);
        // The shadow on the unseen floor lies where no object is: it is in the
        // picture alone, which is asked for without its lines.
        if (outline(space).value(QLatin1String("env")).toObject().value(QLatin1String("ground_shadow")).toBool()) {
            WpSpaceView plain = view;
            plain.flags = WP_VIEW_NO_LINES | WP_VIEW_NO_SKY;
            QImage picture(out.flat.size(), QImage::Format_ARGB32_Premultiplied);
            WpSpaceImages colour {};
            colour.color = reinterpret_cast<uint32_t *>(picture.bits());
            if (!picture.isNull() && wp_space_render(space.handle(), &plain, "", &colour, &why))
                for (int y = 0; y < picture.height(); ++y) {
                    const QRgb *from = reinterpret_cast<const QRgb *>(picture.constScanLine(y));
                    const QRgb *object = reinterpret_cast<const QRgb *>(out.flat.constScanLine(y));
                    QRgb *to = reinterpret_cast<QRgb *>(out.shadow.scanLine(y));
                    for (int x = 0; x < picture.width(); ++x)
                        if (!qAlpha(object[x]) && qAlpha(from[x]))
                            to[x] = from[x];
                }
        }
        // Where nothing is shaded the paint is left clear, so that a shade
        // layer holds the shade alone.
        for (QImage *p : { &out.shade, &out.shadow })
            for (int y = 0; y < p->height(); ++y) {
                QRgb *row = reinterpret_cast<QRgb *>(p->scanLine(y));
                for (int x = 0; x < p->width(); ++x)
                    if (qAlpha(row[x]) == 255 && qRed(row[x]) >= 252 && qGreen(row[x]) >= 252 && qBlue(row[x]) >= 252)
                        row[x] = 0;
            }
        if (!out.shadow.isNull()) {
            QImage smooth(out.shadow.size(), QImage::Format_ARGB32_Premultiplied);
            smooth.fill(Qt::transparent);
            smoothRegion(out.shadow, out.flat, true, smooth);
            smoothRegion(out.shadow, out.flat, false, smooth);
            out.shadow = smooth;
        }
        return out;
    }

    // Leaves out the points that a straight piece would pass anyway.
    void simplify(const Line &line, int from, int to, QVector<bool> &keep)
    {
        if (to - from < 2)
            return;
        const QPointF a = line.points[from], d = line.points[to] - a;
        const double length = std::hypot(d.x(), d.y());
        double worst = 0;
        int at = -1;
        for (int i = from + 1; i < to; ++i) {
            const QPointF p = line.points[i] - a;
            const double off = length > 1e-9 ? std::abs(p.x() * d.y() - p.y() * d.x()) / length : std::hypot(p.x(), p.y());
            const double t = double(i - from) / (to - from);
            const double width = std::abs(line.widths[i] - (line.widths[from] * (1 - t) + line.widths[to] * t));
            const double score = std::max(off / 0.35, width / 0.4);
            if (score > worst)
                worst = score, at = i;
        }
        if (worst > 1 && at > 0) {
            keep[at] = true;
            simplify(line, from, at, keep);
            simplify(line, at, to, keep);
        }
    }

    VectorStroke strokeOf(const Line &line, const QTransform &map, double scale, ColorId ink)
    {
        VectorStroke s;
        s.uid = newUid();
        s.type = StrokeType::Brush;
        s.color = ink;
        s.smooth = false;
        const float widest = std::max(0.1f, *std::max_element(line.widths.cbegin(), line.widths.cend()));
        s.width = float(widest * scale);
        QVector<bool> keep(line.points.size(), false);
        keep.first() = keep.last() = true;
        const int last = int(line.points.size()) - 1;
        // A closed path has no straight piece between its ends.
        keep[last / 2] = true;
        simplify(line, 0, last / 2, keep);
        simplify(line, last / 2, last, keep);
        for (int i = 0; i <= last; ++i)
            if (keep[i]) {
                StrokePoint p;
                p.pos = map.map(line.points[i]);
                p.pressure = std::clamp(line.widths[i] / widest, 0.0f, 1.0f);
                s.points << p;
            }
        return s;
    }

    std::unique_ptr<Layer> drawingLayer(const Scene &scene, const QString &name, Drawing drawing, ArtMode mode)
    {
        auto layer = std::make_unique<Layer>(LayerType::Drawing, name);
        layer->artMode[int(ArtLayer::Line)] = mode;
        drawing.name = QStringLiteral("1");
        layer->drawings.insert_or_assign(drawing.name, std::move(drawing));
        layer->exposure.fill(QStringLiteral("1"), scene.frameCount);
        return layer;
    }

    // The picture placed on the stage: upright there, whatever the layer and
    // camera do to it.
    Drawing painted(const QImage &picture, const QTransform &map)
    {
        Drawing d;
        const QRectF area = map.mapRect(QRectF(picture.rect()));
        const QRect whole = area.toAlignedRect();
        if (whole.isEmpty() || whole.width() > 16384 || whole.height() > 16384)
            return d;
        QImage image(whole.size(), QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::transparent);
        QPainter p(&image);
        p.setRenderHint(QPainter::SmoothPixmapTransform);
        p.setTransform(map * QTransform::fromTranslate(-whole.x(), -whole.y()));
        p.drawImage(0, 0, picture);
        p.end();
        BitmapCanvas &canvas = d.layer(ArtLayer::Line).bitmap;
        canvas.setImage(image);
        canvas.origin = whole.topLeft();
        return d;
    }

    bool empty(const QImage &image)
    {
        for (int y = 0; y < image.height(); ++y) {
            const QRgb *row = reinterpret_cast<const QRgb *>(image.constScanLine(y));
            if (std::any_of(row, row + image.width(), [](QRgb c) { return qAlpha(c) > 0; }))
                return false;
        }
        return true;
    }

    Uid put(Document &doc, Uid layer, const Passes &passes, QString *error)
    {
        const Layer *source = doc.scene().findLayer(layer);
        if (!isSpaceLayer(source) || !source->parent)
            return 0;
        if (!passes.error.isEmpty() || (empty(passes.flat) && passes.lines.isEmpty())) {
            if (error)
                *error = passes.error.isEmpty() ? say("The camera sees nothing to draw.") : passes.error;
            return 0;
        }
        const Scene &scene = doc.scene();
        const Uid parent = source->parent->uid;
        const int index = source->indexInParent();
        // From pixels of the frame to the coordinates of the parent.
        QTransform map = pictureToStage(doc, *source, doc.currentFrame());
        map *= source->parent->worldTransform(doc.currentFrame()).inverted();
        const double scale = std::sqrt(std::abs(map.determinant()));

        const QString text = say("Turn into Drawing");
        doc.beginMacro(text);
        auto folder = std::make_unique<Layer>(LayerType::Group, doc.scene().uniqueLayerName(say("3D drawing")));
        Layer *made = doc.insertLayer(std::move(folder), parent, index, text);
        const Uid group = made ? made->uid : 0;
        Uid lines = 0;
        // Back to front: each goes in on top of the one before.
        const auto add = [&](const QString &name, const QImage &picture, BlendMode blend) {
            if (empty(picture))
                return;
            auto l = drawingLayer(scene, doc.scene().uniqueLayerName(name), painted(picture, map), ArtMode::Bitmap);
            l->blend = blend;
            doc.insertLayer(std::move(l), group, 0, text);
        };
        add(say("3D colours"), passes.flat, BlendMode::Normal);
        add(say("3D shade"), passes.shade, BlendMode::Multiply);
        add(say("3D shadow"), passes.shadow, BlendMode::Multiply);
        if (!passes.lines.isEmpty()) {
            const ColorId ink = scene.palettes.idFor(passes.ink);
            Drawing d;
            QVector<VectorStroke> &strokes = d.layer(ArtLayer::Line).strokes;
            for (const Line &line : passes.lines)
                strokes << strokeOf(line, map, scale, ink);
            if (Layer *l = doc.insertLayer(drawingLayer(scene, doc.scene().uniqueLayerName(say("3D lines")), std::move(d), ArtMode::Vector), group, 0, text))
                lines = l->uid;
        }
        doc.modifyLayer(layer, text, [](Layer &l) { l.visible = false; });
        doc.endMacro();
        if (lines)
            doc.setCurrentLayer(lines);
        return group;
    }

    // The far point lines of one direction run to, on the stage.
    std::optional<QPointF> vanishing(const Scene3D &space, const WpSpaceView &view, const QTransform &toStage,
        const Vec &eye, const Vec &forward, Vec direction)
    {
        const double along = dot(direction, forward);
        if (std::abs(along) < 0.03) // As good as parallel
            return std::nullopt;
        if (along < 0)
            direction = direction * -1.0;
        const Vec far = eye + direction * 1e7;
        double out[3];
        if (!wp_space_project(space.handle(), &view, "", far.data(), out))
            return std::nullopt;
        return toStage.map(QPointF(out[0], out[1]));
    }

} // namespace

Uid turnIntoDrawing(Document &doc, Uid layer, QString *error)
{
    const Layer *l = doc.scene().findLayer(layer);
    if (!isSpaceLayer(l)) {
        if (error)
            *error = say("There is no 3D layer to draw.");
        return 0;
    }
    return put(doc, layer, compute(*posed(*l, doc.currentFrame()), { doc.scene().width, doc.scene().height }), error);
}

void turnIntoDrawingLater(const AppContext &ctx)
{
    Document *doc = ctx.doc;
    const Uid layer = doc ? activeLayer(*doc) : 0;
    const Layer *l = doc ? doc->scene().findLayer(layer) : nullptr;
    const QPointer<ToolManager> tools = ctx.tools;
    if (!isSpaceLayer(l)) {
        if (tools)
            emit tools->message(say("There is no 3D layer to draw."), 4000);
        return;
    }
    const auto scene = posed(*l, doc->currentFrame());
    const QSize frame(doc->scene().width, doc->scene().height);
    const quint64 revision = l->generator.space->revision();
    auto passes = std::make_shared<Passes>();
    QPointer<StatusTask> status;
    if (auto *window = qobject_cast<MainWindow *>(ctx.window))
        status = new StatusTask(window, say("Drawing the 3D scene"), [] {});
    QThread *thread = QThread::create([scene, frame, passes] { *passes = compute(*scene, frame); });
    QObject::connect(thread, &QThread::finished, doc, [=] {
        thread->deleteLater();
        if (status)
            status->deleteLater();
        const Layer *now = doc->scene().findLayer(layer);
        QString error;
        if (!isSpaceLayer(now) || now->generator.space->revision() != revision)
            error = say("The 3D scene changed meanwhile. Try again.");
        else if (put(*doc, layer, *passes, &error) && tools) {
            tools->setCurrentTool(QStringLiteral("brush"));
            emit tools->message(say("Lines, colours and shade are on layers of their own. The 3D layer is hidden."), 6000);
        }
        if (!error.isEmpty() && tools)
            emit tools->message(error, 5000);
    });
    thread->start();
}

bool perspectiveGuides(Document &doc, Uid layer, QString *error)
{
    const Layer *l = doc.scene().findLayer(layer);
    if (!isSpaceLayer(l)) {
        if (error)
            *error = say("There is no 3D layer to take a view from.");
        return false;
    }
    const auto space = posed(*l, doc.currentFrame());
    const QSize frame(doc.scene().width, doc.scene().height);
    const WpSpaceView view = frameView(frame);
    const QTransform toStage = pictureToStage(doc, *l, doc.currentFrame());
    const QJsonObject camera = outline(*space).value(QLatin1String("camera")).toObject();
    const Vec eye = vecOf(camera.value(QLatin1String("eye")));
    const Vec forward = normalised(vecOf(camera.value(QLatin1String("target"))) - eye);
    const bool upright = camera.value(QLatin1String("upright")).toBool();
    if (camera.value(QLatin1String("ortho")).toDouble() > 0) {
        if (error)
            *error = say("A view without perspective has no vanishing points.");
        return false;
    }
    const auto x = vanishing(*space, view, toStage, eye, forward, { 1, 0, 0 });
    const auto z = vanishing(*space, view, toStage, eye, forward, { 0, 0, 1 });
    const auto y = upright ? std::nullopt : vanishing(*space, view, toStage, eye, forward, { 0, 1, 0 });
    // Where the horizon crosses the middle of the picture.
    const Vec level = normalised({ forward[0], 0, forward[2] });
    const auto ahead = vanishing(*space, view, toStage, eye, length(level) > 0 ? forward : Vec { 0, 0, -1 },
        length(level) > 0 ? level : Vec { 0, 0, -1 });
    Guide g;
    g.uid = newUid();
    g.name = say("From the 3D view");
    g.horizonY = ahead ? ahead->y() : x ? x->y() : z ? z->y() : 0;
    const auto first = x ? x : z;
    if (!first) {
        if (error)
            *error = say("From straight above there are no vanishing points to show.");
        return false;
    }
    if (y) {
        // Three points: the third below when one looks down on things.
        g.type = forward[1] < 0 ? Guide::Type::Perspective3Bird : Guide::Type::Perspective3Worm;
        const QPointF centre = toStage.map(QPointF(frame.width() / 2.0, frame.height() / 2.0));
        const auto other = [&] { return QPointF(centre.x() + (first->x() > centre.x() ? -1e6 : 1e6), g.horizonY); };
        g.vp1 = x ? *x : other();
        g.vp2 = z ? *z : other();
        g.vp3 = *y;
    } else if (x && z) {
        g.type = Guide::Type::Perspective2;
        g.vp1 = x->x() < z->x() ? *x : *z;
        g.vp2 = x->x() < z->x() ? *z : *x;
    } else {
        g.type = Guide::Type::Perspective1;
        g.vp1 = *first;
    }
    doc.modifyGuides(say("Perspective Guides"), [&](QVector<Guide> &all) {
        // One from the view is enough: the new view replaces it.
        all.removeIf([&](const Guide &other) { return other.name == g.name; });
        all.push_back(g);
    });
    return true;
}

} // namespace wp::space

namespace wp {

namespace {
    bool hasSpace(const AppContext &c) { return c.doc && space::activeLayer(*c.doc) != 0; }
    bool hasView(const AppContext &c) { return c.doc && space::viewLayer(*c.doc) != 0; }
}

WP_REGISTER_COMMAND({ "insert.3d.draw", QT_TRANSLATE_NOOP("wp::Commands", "Turn into &Drawing"),
    "Insert/3D", 310, {}, [](const AppContext &c) { space::turnIntoDrawingLater(c); }, hasSpace, {},
    "space/draw" })
WP_REGISTER_COMMAND({ "insert.3d.guides",
    QT_TRANSLATE_NOOP("wp::Commands", "Perspective &Guides from this View"), "Insert/3D", 320, {},
    [](const AppContext &c) {
        QString error;
        if (!space::perspectiveGuides(*c.doc, space::viewLayer(*c.doc), &error) && c.tools)
            emit c.tools->message(error, 5000);
    },
    hasView, {}, "space/guides" })

} // namespace wp
