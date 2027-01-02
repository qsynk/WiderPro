#include "app/space/SpaceFromDrawing.h"

#include "app/space/SpaceDoc.h"
#include "app/space/SpaceWhere.h"
#include "core/Document.h"
#include "core/Scene.h"
#include "render/Renderer.h"

#include <QColor>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QPainter>
#include <QTemporaryDir>
#include <QUndoStack>

#include <optional>

#include <algorithm>
#include <cmath>
#include <vector>

namespace wp::space {

namespace {

    QString say(const char *text) { return QCoreApplication::translate("wp::Space", text); }

    constexpr int kTexture = 1024; // Pixels of a new texture
    constexpr int kSide = 800; // Pixels the shapes are found at
    constexpr int kMost = 12; // Shapes made at a time

    // Douglas and Peucker: drops points that lie near the line of their
    // neighbours.
    void thin(const QVector<QPointF> &p, int a, int b, double far, std::vector<bool> &keep)
    {
        if (b <= a + 1)
            return;
        const QPointF d = p[b] - p[a];
        const double length = std::hypot(d.x(), d.y());
        double most = 0;
        int at = a;
        for (int i = a + 1; i < b; ++i) {
            const QPointF q = p[i] - p[a];
            const double off = length > 1e-9 ? std::abs(q.x() * d.y() - q.y() * d.x()) / length
                                             : std::hypot(q.x(), q.y());
            if (off > most)
                most = off, at = i;
        }
        if (most <= far)
            return;
        keep[size_t(at)] = true;
        thin(p, a, at, far, keep);
        thin(p, at, b, far, keep);
    }

    QVector<QPointF> simplified(const QVector<QPointF> &p, double far, bool closed)
    {
        if (p.size() < 4)
            return p;
        std::vector<bool> keep(size_t(p.size()), false);
        keep.front() = keep.back() = true;
        int middle = int(p.size()) - 1;
        if (closed) { // The far side holds as well
            double most = 0;
            for (int i = 1; i < p.size(); ++i) {
                const double d = std::hypot(p[i].x() - p[0].x(), p[i].y() - p[0].y());
                if (d > most)
                    most = d, middle = i;
            }
            keep[size_t(middle)] = true;
        }
        thin(p, 0, middle, far, keep);
        thin(p, middle, int(p.size()) - 1, far, keep);
        QVector<QPointF> out;
        for (int i = 0; i < p.size(); ++i)
            if (keep[size_t(i)])
                out << p[i];
        return out;
    }

    struct Found {
        std::vector<int> pixels;
        int first = 0; // The highest, then leftmost: on the outline
    };

    // The outline of the marked region, walked with it on the right (Moore).
    QVector<QPointF> walk(const std::vector<int> &label, int w, int h, int mine, int start)
    {
        static const int dx[8] = { -1, -1, 0, 1, 1, 1, 0, -1 }, dy[8] = { 0, -1, -1, -1, 0, 1, 1, 1 };
        const auto in = [&](int x, int y) {
            return x >= 0 && y >= 0 && x < w && y < h && label[size_t(y) * w + x] == mine;
        };
        QVector<QPointF> out;
        int x = start % w, y = start / w, back = 0; // Came from the left
        const int sx = x, sy = y;
        for (int steps = 0; steps < 8 * w * h; ++steps) {
            out << QPointF(x + 0.5, y + 0.5);
            int k = 1;
            for (; k <= 8; ++k)
                if (in(x + dx[(back + k) % 8], y + dy[(back + k) % 8]))
                    break;
            if (k > 8)
                break; // One pixel
            const int to = (back + k) % 8, before = (back + k + 7) % 8;
            // The neighbour looked at just before is empty: come from there.
            const int ex = x + dx[before], ey = y + dy[before];
            x += dx[to], y += dy[to];
            for (back = 0; back < 7; ++back)
                if (x + dx[back] == ex && y + dy[back] == ey)
                    break;
            if (x == sx && y == sy)
                break;
        }
        return out;
    }

    // What the current drawing layer shows, on nothing, at most kSide large.
    QImage drawingOf(const Document &doc, Uid layer, double *scale, int most = kSide)
    {
        const Scene &s = doc.scene();
        *scale = std::min(1.0, double(most) / std::max({ s.width, s.height, 1 }));
        const Layer *l = s.findLayer(layer);
        QImage out(std::max(1, qRound(s.width * *scale)), std::max(1, qRound(s.height * *scale)),
            QImage::Format_ARGB32_Premultiplied);
        out.fill(Qt::transparent);
        if (l) {
            QPainter p(&out);
            p.setRenderHint(QPainter::Antialiasing);
            p.setTransform(s.cameraToOutput(doc.currentFrame(), *scale));
            Renderer::Options options;
            options.drawBackground = false;
            Renderer::drawLayer(p, s, *l, doc.currentFrame(), options);
        }
        return out;
    }

    struct Place {
        Uid layer = 0, drawing = 0;
        std::shared_ptr<const Scene3D> space;
        WpSpaceView view;
        Vec origin {}, right {}, up {}, back {};
        double azimuth = 0, elevation = 0;

        // Where the ray through a pixel of the frame meets the plane that
        // stands `toward` metres before the origin, in that plane.
        QPointF on(const QPointF &pixel, double toward) const
        {
            double from[3], dir[3];
            if (!wp_space_ray(space->handle(), &view, "", pixel.x(), pixel.y(), from, dir))
                return {};
            const Vec o { from[0], from[1], from[2] }, d { dir[0], dir[1], dir[2] };
            const double ahead = dot(d, back);
            if (std::abs(ahead) < 1e-6)
                return {};
            const Vec p = o + d * ((toward - dot(o - origin, back)) / ahead) - origin;
            return { dot(p, right), dot(p, up) };
        }
    };

    // The 3D layer the solid goes into, with a camera to measure by. Empty
    // scenes look straight ahead, so that the drawing is kept to the pixel.
    Place placeFor(Document &doc, Uid drawing)
    {
        Place p;
        p.drawing = drawing;
        p.layer = layerForNew(doc);
        const Layer *l = doc.scene().findLayer(p.layer);
        if (!isSpaceLayer(l))
            return p;
        auto space = posed(*l, doc.currentFrame());
        if (objects(*space).isEmpty())
            if (auto next = space->edited(QStringLiteral("cam eye=0,0,5 target=0,0,0 lens=50 shift=0,0 roll=0")))
                space = next;
        p.space = space;
        p.view = frameView({ doc.scene().width, doc.scene().height });
        const QJsonObject camera = outline(*space).value(QLatin1String("camera")).toObject();
        const Vec eye = vecOf(camera.value(QLatin1String("eye")));
        p.origin = vecOf(camera.value(QLatin1String("target")));
        p.back = normalised(eye - p.origin);
        p.right = normalised(cross({ 0, 1, 0 }, p.back));
        if (length(p.right) < 0.5)
            p.right = { 1, 0, 0 };
        p.up = cross(p.back, p.right);
        const double pi = 3.14159265358979323846;
        p.azimuth = std::atan2(p.back[0], p.back[2]) * 180 / pi;
        p.elevation = std::asin(std::clamp(p.back[1], -1.0, 1.0)) * 180 / pi;
        return p;
    }

    QString number(double v) { return QString::number(std::abs(v) < 1e-6 ? 0.0 : v, 'g', 7); }

    // Puts the lines into the 3D layer, on the floor if it was empty, and
    // hides the drawing.
    int put(Document &doc, const Place &p, const QStringList &lines, double lowest, const QString &text,
        QString *error)
    {
        const bool first = objects(*p.space).isEmpty();
        auto next = p.space->clone();
        if (!next->apply(lines.join(QLatin1Char('\n')), error))
            return 0;
        const int made = currentObject(*next);
        if (first) {
            // The floor comes under the shape; camera and shape go up together.
            QString lift = QStringLiteral("cam eye=0,%1,5 target=0,%1,0").arg(number(-lowest));
            for (const QJsonValue &v : objects(*next)) {
                const QJsonObject o = v.toObject();
                const Vec at = vecOf(o.value(QLatin1String("pos"))) + Vec { 0, -lowest, 0 };
                lift += QStringLiteral("\nxf %1 pos=%2").arg(o.value(QLatin1String("id")).toInt()).arg(commas(at));
            }
            if (!next->apply(lift, error))
                return 0;
        }
        commit(doc, p.layer, std::move(next), text);
        doc.modifyLayer(p.drawing, text, [](Layer &l) { l.visible = false; });
        return made;
    }

    template <typename Make>
    int solid(Document &doc, const QString &text, QString *error, const Make &make)
    {
        const Layer *current = doc.currentLayer();
        const auto fail = [&](const QString &why) {
            if (error)
                *error = why;
            return 0;
        };
        if (!current || !current->isDrawingLayer())
            return fail(say("Choose the layer with the drawing first."));
        const Uid drawing = current->uid;
        double scale = 1;
        QVector<Shape2D> shapes = shapesOf(drawingOf(doc, drawing, &scale));
        if (shapes.isEmpty())
            return fail(say("Draw a closed shape first: there is nothing on this layer to make solid."));
        for (Shape2D &s : shapes)
            for (QPointF &p : s.outline)
                p /= scale;
        doc.beginMacro(text);
        const Place place = placeFor(doc, drawing);
        const int made = place.space ? make(place, shapes) : 0;
        doc.setCurrentLayer(made ? place.layer : drawing);
        doc.endMacro();
        if (!made)
            doc.undoStack()->undo();
        return made;
    }

    QString colourOf(const Shape2D &s)
    {
        return s.colour.isValid() ? s.colour.name() : QStringLiteral("#d9d6d0");
    }

} // namespace

QVector<Shape2D> shapesOf(const QImage &picture)
{
    const int w = picture.width(), h = picture.height();
    if (w < 3 || h < 3)
        return {};
    const QImage img = picture.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    const auto pixel = [&](int i) { return reinterpret_cast<const QRgb *>(img.constScanLine(i / w))[i % w]; };
    // 0: empty or not yet seen, -1: outside, >0: a shape.
    std::vector<int> label(size_t(w) * h, 0), open;
    const auto empty = [&](int i) { return label[size_t(i)] == 0 && qAlpha(pixel(i)) < 128; };
    const auto outside = [&](int i) {
        if (empty(i)) {
            label[size_t(i)] = -1;
            open.push_back(i);
        }
    };
    for (int x = 0; x < w; ++x)
        outside(x), outside((h - 1) * w + x);
    for (int y = 0; y < h; ++y)
        outside(y * w), outside(y * w + w - 1);
    while (!open.empty()) {
        const int i = open.back();
        open.pop_back();
        const int x = i % w, y = i / w;
        if (x > 0)
            outside(i - 1);
        if (x < w - 1)
            outside(i + 1);
        if (y > 0)
            outside(i - w);
        if (y < h - 1)
            outside(i + w);
    }
    std::vector<Found> found;
    const int least = std::max(30, w * h / 2500);
    for (int start = 0; start < w * h; ++start) {
        if (label[size_t(start)] != 0)
            continue;
        Found f;
        f.first = start;
        const int mine = int(found.size()) + 1;
        label[size_t(start)] = mine;
        f.pixels.push_back(start);
        for (size_t at = 0; at < f.pixels.size(); ++at) {
            const int i = f.pixels[at], x = i % w, y = i / w;
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx) {
                    const int nx = x + dx, ny = y + dy;
                    if (nx >= 0 && ny >= 0 && nx < w && ny < h && label[size_t(ny) * w + nx] == 0) {
                        label[size_t(ny) * w + nx] = mine;
                        f.pixels.push_back(ny * w + nx);
                    }
                }
        }
        found.push_back(std::move(f));
    }
    std::vector<int> order;
    for (size_t i = 0; i < found.size(); ++i)
        if (int(found[i].pixels.size()) >= least)
            order.push_back(int(i));
    std::stable_sort(order.begin(), order.end(),
        [&](int a, int b) { return found[size_t(a)].pixels.size() > found[size_t(b)].pixels.size(); });
    QVector<Shape2D> out;
    for (const int i : order) {
        if (out.size() >= kMost)
            break;
        const Found &f = found[size_t(i)];
        Shape2D shape;
        shape.outline = simplified(walk(label, w, h, i + 1, f.first), 1.2, true);
        if (shape.outline.size() < 3)
            continue;
        // A filled shape gives its colour; a line round nothing does not.
        qint64 ink = 0, r = 0, g = 0, b = 0;
        for (const int p : f.pixels) {
            const QRgb c = pixel(p);
            if (qAlpha(c) >= 128) {
                const QRgb u = qUnpremultiply(c);
                ++ink, r += qRed(u), g += qGreen(u), b += qBlue(u);
            }
        }
        if (ink > qint64(f.pixels.size()) * 6 / 10)
            shape.colour = QColor(int(r / ink), int(g / ink), int(b / ink));
        out << shape;
    }
    return out;
}

int pullDrawing(Document &doc, double depth, QString *error)
{
    const QString text = say("Pull Drawing into Depth");
    return solid(doc, text, error, [&](const Place &place, const QVector<Shape2D> &shapes) {
        QStringList lines;
        double lowest = 1e30;
        for (const Shape2D &s : shapes) {
            // How thick: from the size of the shape as it lies on the middle plane.
            double left = 1e30, right = -1e30, low = 1e30, high = -1e30;
            for (const QPointF &p : s.outline) {
                const QPointF at = place.on(p, 0);
                left = std::min(left, at.x()), right = std::max(right, at.x());
                low = std::min(low, at.y()), high = std::max(high, at.y());
            }
            const double thick = depth > 0 ? depth : std::max(0.01, std::min(right - left, high - low) * 0.25);
            // The front face lies where the drawing was.
            QStringList points;
            double mx = 0, my = 0;
            QVector<QPointF> at;
            for (const QPointF &p : s.outline)
                at << place.on(p, thick / 2), mx += at.last().x(), my += at.last().y();
            mx /= at.size(), my /= at.size();
            for (const QPointF &p : std::as_const(at)) {
                points << number(p.x() - mx) + QLatin1Char(',') + number(p.y() - my);
                lowest = std::min(lowest, place.origin[1] + (place.up * p.y())[1]);
            }
            const Vec pos = place.origin + place.right * mx + place.up * my;
            lines << QStringLiteral("obj + outline pts=%1 depth=%2 at=%3 rot=%4,%5,0 color=%6 name=Drawing")
                         .arg(points.join(QLatin1Char(';')), number(thick), commas(pos), number(-place.elevation),
                             number(place.azimuth), colourOf(s));
        }
        return put(doc, place, lines, lowest, text, error);
    });
}

int turnDrawing(Document &doc, QString *error)
{
    const QString text = say("Turn Drawing Round");
    return solid(doc, text, error, [&](const Place &place, const QVector<Shape2D> &shapes) {
        QStringList lines;
        double lowest = 1e30;
        for (const Shape2D &s : shapes) {
            double left = 1e30, right = -1e30, top = 1e30, bottom = -1e30;
            for (const QPointF &p : s.outline) {
                left = std::min(left, p.x()), right = std::max(right, p.x());
                top = std::min(top, p.y()), bottom = std::max(bottom, p.y());
            }
            const double axis = (left + right) / 2;
            // Half the width of the shape at each height, from the bottom up.
            QVector<QPointF> profile; // (radius, y) in pixels
            const int rows = std::clamp(int((bottom - top) / 2), 2, 200);
            for (int i = 0; i <= rows; ++i) {
                const double y = bottom - (bottom - top) * std::clamp(double(i), 0.4, rows - 0.4) / rows;
                double a = 1e30, b = -1e30;
                for (int k = 0; k < s.outline.size(); ++k) {
                    const QPointF p = s.outline[k], q = s.outline[(k + 1) % s.outline.size()];
                    if ((p.y() <= y) == (q.y() <= y))
                        continue;
                    const double x = p.x() + (q.x() - p.x()) * (y - p.y()) / (q.y() - p.y());
                    a = std::min(a, x), b = std::max(b, x);
                }
                if (b >= a)
                    profile << QPointF((b - a) / 2, y);
            }
            profile = simplified(profile, 1.2, false);
            if (profile.size() < 2)
                continue;
            const double middle = place.on({ axis, (top + bottom) / 2 }, 0).y();
            const double across = place.on({ axis, (top + bottom) / 2 }, 0).x();
            QStringList points;
            for (const QPointF &p : std::as_const(profile)) {
                const QPointF at = place.on({ axis, p.y() }, 0);
                const double r = place.on({ axis + p.x(), p.y() }, 0).x() - at.x();
                points << number(std::max(0.0, r)) + QLatin1Char(',') + number(at.y() - middle);
                lowest = std::min(lowest, place.origin[1] + (place.up * at.y())[1]);
            }
            const Vec pos = place.origin + place.right * across + place.up * middle;
            lines << QStringLiteral("obj + lathe pts=%1 seg=32 at=%2 rot=0,%3,0 color=%4 name=Turned")
                         .arg(points.join(QLatin1Char(';')), commas(pos), number(place.azimuth), colourOf(s));
        }
        if (lines.isEmpty())
            return 0;
        return put(doc, place, lines, lowest, text, error);
    });
}

namespace {

    struct Painting {
        Uid from = 0, layer = 0;
        quint64 revision = 0;
        int frame = 0;
        QImage picture; // Of the drawing, in the camera's frame
        std::shared_ptr<Scene3D> next; // A copy that takes the paint
        int painted = -1;
        QString error;
    };

    std::shared_ptr<Painting> preparePainting(Document &doc, QString *error)
    {
        const auto fail = [&](const QString &why) {
            if (error)
                *error = why;
            return nullptr;
        };
        const Layer *current = doc.currentLayer();
        if (!current || !current->isDrawingLayer() || !doc.currentDrawing())
            return fail(say("Paint on a drawing layer over the model first."));
        const Layer *model = doc.scene().findLayer(activeLayer(doc));
        if (!isSpaceLayer(model))
            return fail(say("There is no 3D model to paint on."));
        auto p = std::make_shared<Painting>();
        p->from = current->uid;
        p->layer = model->uid;
        p->revision = model->generator.space->revision();
        p->frame = doc.currentFrame();
        double scale = 1;
        p->picture = drawingOf(doc, p->from, &scale, 4096);
        p->next = posed(*model, p->frame)->clone();
        return p;
    }

    // The layer's place and the camera of the page are left out: the painting
    // is already in the camera's frame. May run on a thread of its own.
    void runPainting(Painting &p) { p.painted = p.next->paintOnto(p.picture, kTexture, &p.error); }

    int finishPainting(Document &doc, Painting &p, QString *error)
    {
        const auto fail = [&](const QString &why) {
            if (error)
                *error = why;
            return 0;
        };
        if (p.painted < 0)
            return fail(p.error);
        if (!p.painted)
            return fail(say("Nothing of the drawing lies over a model."));
        // Neither the model nor the drawing may have moved on: its strokes are
        // cleared below.
        const Layer *model = doc.scene().findLayer(p.layer);
        double scale = 1;
        if (!isSpaceLayer(model) || model->generator.space->revision() != p.revision
            || doc.currentFrame() != p.frame || doc.currentLayerUid() != p.from || !doc.currentDrawing()
            || drawingOf(doc, p.from, &scale, 4096) != p.picture)
            return fail(say("The drawing or the model changed meanwhile. Try again."));
        const QString text = say("Paint onto Model");
        doc.beginMacro(text);
        commit(doc, p.layer, std::move(p.next), text);
        // The paint is on the model now, so the drawing is free for more.
        Drawing *drawing = doc.currentDrawing();
        const std::optional<Drawing> before = *drawing;
        for (int i = 0; i < kArtLayerCount; ++i)
            drawing->layer(ArtLayer(i)).clear();
        for (auto &[uid, art] : drawing->subArt)
            art.clear();
        doc.commitDrawing(p.from, drawing->name, before, text);
        doc.endMacro();
        return p.painted;
    }

} // namespace

int paintDrawing(Document &doc, QString *error)
{
    const auto p = preparePainting(doc, error);
    if (!p)
        return 0;
    runPainting(*p);
    return finishPainting(doc, *p, error);
}

Cancel paintDrawingLater(const AppContext &ctx, std::function<void(int painted, const QString &error)> done)
{
    QString error;
    const auto p = ctx.doc ? preparePainting(*ctx.doc, &error) : nullptr;
    const auto finish = [ctx, done](int painted, const QString &why) {
        tell(ctx, painted ? say("Painted onto the model. Turn it to see the paint stay.") : why);
        if (done)
            done(painted, why);
    };
    if (!p) {
        finish(0, error);
        return {};
    }
    Document *doc = ctx.doc;
    return beside(
        ctx, say("Painting onto the model"), [p] { runPainting(*p); },
        [doc, p, finish](bool cancelled) {
            QString why;
            const int painted = cancelled ? 0 : finishPainting(*doc, *p, &why);
            finish(painted, cancelled ? say("Cancelled. Nothing was changed.") : why);
        });
}

// Written into a folder beside the file and moved into place at the end, so
// that a cancelled export leaves nothing behind and an old file as it was.
Cancel exportModelLater(const AppContext &ctx, const QString &path, const QString &options,
    std::function<void(const QString &error)> done)
{
    const auto finish = [ctx, path, done](const QString &error) {
        tell(ctx, error.isEmpty() ? say("Written: %1").arg(QFileInfo(path).fileName()) : error);
        if (done)
            done(error);
    };
    const Layer *l = ctx.doc ? ctx.doc->scene().findLayer(activeLayer(*ctx.doc)) : nullptr;
    if (!l) {
        finish(say("There is no 3D layer to write."));
        return {};
    }
    const auto scene = posed(*l, ctx.doc->currentFrame());
    auto folder = std::make_shared<QTemporaryDir>(QFileInfo(path).absolutePath() + QStringLiteral("/.export-XXXXXX"));
    auto error = std::make_shared<QString>();
    if (!folder->isValid()) {
        finish(say("Nothing can be written in that folder."));
        return {};
    }
    return beside(
        ctx, say("Writing %1").arg(QFileInfo(path).fileName()),
        [scene, folder, path, options, error] {
            scene->exportModel(folder->filePath(QFileInfo(path).fileName()), options, nullptr, error.get());
        },
        [folder, path, error, finish](bool cancelled) {
            if (cancelled)
                return finish(say("Cancelled. Nothing was written."));
            if (!error->isEmpty())
                return finish(*error);
            const QDir to(QFileInfo(path).absolutePath());
            for (const QString &name : QDir(folder->path()).entryList(QDir::Files)) {
                QFile::remove(to.filePath(name));
                if (!QFile::rename(folder->filePath(name), to.filePath(name)))
                    return finish(say("%1 could not be written.").arg(name));
            }
            finish({});
        });
}

} // namespace wp::space
