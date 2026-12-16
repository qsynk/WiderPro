#include "tools/layout/LayoutTemplate.h"

#include "app/CommandRegistry.h"
#include "tools/ToolManager.h"
#include "tools/annotate/NoteArt.h"
#include "tools/select/SelectTool.h"

#include <QCoreApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QMainWindow>
#include <QMessageBox>
#include <QSpinBox>

#include <algorithm>
#include <cmath>

namespace wp::layout {

QString templateLayerName()
{
    return QCoreApplication::translate("wp::Layout", "LO template");
}

namespace {

QVector<QPointF> rectPoints(const QRectF &r)
{
    return { r.topLeft(), r.topRight(), r.bottomRight(), r.bottomLeft(), r.topLeft() };
}

VectorStroke rectStroke(const QRectF &r, ColorId c, double width)
{
    VectorStroke s = noteart::makeStroke(rectPoints(r), c, width, false);
    s.closed = true;
    s.cap = Qt::SquareCap;
    s.join = Qt::MiterJoin;
    return s;
}

QRectF scaledAboutCentre(const QRectF &r, double f)
{
    const QPointF c = r.center();
    return QRectF(c.x() - r.width() * f / 2, c.y() - r.height() * f / 2, r.width() * f,
        r.height() * f);
}

} // namespace

ArtContent buildTemplateArt(const Scene &scene)
{
    ArtContent art;
    // Pure geometry: the colour is assigned by createTemplateLayer.
    const ColorId c = 0;
    const double W = scene.width, H = scene.height;
    const QRectF cam = scene.cameraRect();
    const double line = std::max(1.5, W / 640.0);
    const double thin = std::max(1.0, line / 2.0);

    const QRectF f110 = scaledAboutCentre(cam, 1.1);
    const double headerH = 0.13 * H;
    const QRectF paper(f110.left() - 0.06 * W, f110.top() - 0.02 * H - headerH - 0.04 * H,
        f110.width() + 0.12 * W, f110.height() + 0.06 * H + headerH + 0.06 * H);
    art.strokes.push_back(rectStroke(paper, c, line));
    art.strokes.push_back(rectStroke(f110, c, thin));
    art.strokes.push_back(rectStroke(cam, c, line));

    // Centre marks of the standard frame.
    const double tick = 0.02 * H;
    const QPointF mid = cam.center();
    art.strokes.push_back(noteart::makeStroke(
        { QPointF(mid.x() - tick, mid.y()), QPointF(mid.x() + tick, mid.y()) }, c, thin, false));
    art.strokes.push_back(noteart::makeStroke(
        { QPointF(mid.x(), mid.y() - tick), QPointF(mid.x(), mid.y() + tick) }, c, thin, false));
    for (const QPointF &p : { QPointF(cam.center().x(), cam.top()),
             QPointF(cam.center().x(), cam.bottom()), QPointF(cam.left(), cam.center().y()),
             QPointF(cam.right(), cam.center().y()) }) {
        const bool horizontalEdge = p.y() == cam.top() || p.y() == cam.bottom();
        const QPointF d = horizontalEdge ? QPointF(0, tick) : QPointF(tick, 0);
        art.strokes.push_back(noteart::makeStroke({ p - d, p + d }, c, thin, false));
    }

    const double label = std::max(10.0, 0.024 * H);
    art.fills.push_back(noteart::textFill(
        QPointF(cam.left() + label * 0.5, cam.top() + label * 1.4),
        QCoreApplication::translate("wp::Layout", "標準フレーム  STANDARD FRAME"), label, c));
    art.fills.push_back(noteart::textFill(
        QPointF(f110.left() + label * 0.3, f110.top() - label * 0.4), QStringLiteral("110"), label, c));
    art.fills.push_back(noteart::textFill(
        QPointF(cam.left() + label * 0.5, cam.bottom() - label * 0.6), QStringLiteral("100"), label, c));

    // Header: TITLE / NO. / S. / C. / TIME.
    const double inner = paper.width() - 0.04 * W;
    const double x0 = paper.left() + 0.02 * W;
    const double y0 = paper.top() + 0.02 * H;
    const CutInfo &cut = scene.cut;
    const QString part = cut.part.isEmpty() ? QString() : QStringLiteral(" ") + cut.part;
    struct Box {
        QString label, value;
        double share;
    };
    const Box boxes[] = {
        { QCoreApplication::translate("wp::Layout", "TITLE"), cut.title, 0.38 },
        { QCoreApplication::translate("wp::Layout", "NO."), cut.episode, 0.12 },
        { QCoreApplication::translate("wp::Layout", "S."), cut.scene, 0.12 },
        { QCoreApplication::translate("wp::Layout", "C."), cut.cut + part, 0.16 },
        { QCoreApplication::translate("wp::Layout", "TIME"),
            secondsPlusFrames(scene.frameCount, scene.fps), 0.22 },
    };
    double x = x0;
    for (const Box &b : boxes) {
        const double w = inner * b.share;
        const QRectF r(x, y0, w, headerH);
        art.strokes.push_back(rectStroke(r, c, thin));
        art.fills.push_back(noteart::textFill(
            QPointF(r.left() + headerH * 0.08, r.top() + headerH * 0.24), b.label, headerH * 0.18, c));
        if (!b.value.isEmpty())
            art.fills.push_back(noteart::textFill(
                QPointF(r.left() + headerH * 0.12, r.bottom() - headerH * 0.2), b.value,
                headerH * 0.40, c, true));
        x += w;
    }
    return art;
}

Uid createTemplateLayer(Document *doc)
{
    if (!doc)
        return 0;
    Scene &scene = doc->scene();
    const Uid keepLayer = doc->currentLayerUid();
    const Uid keepSub = doc->currentSubLayer();

    doc->beginMacro(QCoreApplication::translate("wp::Layout", "Create Layout Template"));
    // Inside the macro: on the first run it adds the colour to the palette,
    // which must undo together with the template.
    const ColorId blue = noteart::ensureColour(doc, noteart::NoteColour::Layout);
    Layer *layer = nullptr;
    for (Layer *l : scene.drawingLayers())
        if (l->name == templateLayerName()) {
            layer = l;
            break;
        }
    if (!layer) {
        const Uid root = scene.root->uid;
        layer = doc->addLayer(LayerType::Drawing, templateLayerName(), root,
            int(scene.root->children.size()));
    }
    if (!layer) {
        doc->endMacro();
        return 0;
    }
    const Uid uid = layer->uid;
    const Uid sub = noteart::ensureNotesSubLayer(
        doc, uid, QCoreApplication::translate("wp::Layout", "Layout paper"));

    // One drawing exposed on every frame.
    QString name = layer->drawingNameAt(0);
    if (name.isEmpty() || !layer->findDrawing(name)) {
        name = doc->createDrawing(uid, 0);
    }
    layer = scene.findLayer(uid);
    doc->setExposure(uid, QVector<QString>(scene.frameCount, name),
        QCoreApplication::translate("wp::Layout", "Expose Layout"));

    ArtContent art = buildTemplateArt(scene);
    for (VectorStroke &s : art.strokes)
        s.color = blue;
    for (FillRegion &f : art.fills)
        f.color = blue;
    layer = scene.findLayer(uid);
    if (Drawing *d = layer->findDrawing(name)) {
        const Drawing before = *d;
        d->subArt[sub] = art;
        doc->commitDrawing(uid, name, before,
            QCoreApplication::translate("wp::Layout", "Layout Template"));
    }
    doc->modifyLayer(uid, QCoreApplication::translate("wp::Layout", "Lock Layout"),
        [](Layer &l) { l.locked = true; });
    doc->endMacro();

    if (keepLayer && scene.findLayer(keepLayer)) {
        doc->setCurrentLayer(keepLayer);
        doc->setCurrentSubLayer(keepSub);
    }
    return uid;
}

QVector<QRectF> findFrameRectangles(const Document &doc, const sel::ItemSet *selection)
{
    QVector<QRectF> out;
    const Layer *l = doc.currentLayer();
    const Drawing *d = l ? l->drawingAt(doc.currentFrame()) : nullptr;
    if (!d)
        return out;
    const QTransform toStage = l->worldTransform(doc.currentFrame());

    auto consider = [&](const ArtContent &art, int artIndex) {
        for (const VectorStroke &s : art.strokes) {
            if (selection && artIndex >= 0 && !selection->contains(ArtLayer(artIndex), s.uid))
                continue;
            if (selection && artIndex < 0 && !selection->isEmpty())
                continue;
            if (s.points.size() < 4)
                continue;
            const bool closed = s.closed || s.points.first().pos == s.points.last().pos;
            if (!closed)
                continue;
            double x0 = s.points.first().pos.x(), x1 = x0, y0 = s.points.first().pos.y(), y1 = y0;
            for (const StrokePoint &p : s.points) {
                x0 = std::min(x0, p.pos.x());
                x1 = std::max(x1, p.pos.x());
                y0 = std::min(y0, p.pos.y());
                y1 = std::max(y1, p.pos.y());
            }
            const QRectF b(QPointF(x0, y0), QPointF(x1, y1));
            if (b.width() < 1 || b.height() < 1)
                continue;
            const double tol = std::max(b.width(), b.height()) * 0.02 + 0.5;
            bool onEdges = true;
            for (const StrokePoint &p : s.points) {
                const bool nearX = std::abs(p.pos.x() - b.left()) <= tol
                    || std::abs(p.pos.x() - b.right()) <= tol;
                const bool nearY = std::abs(p.pos.y() - b.top()) <= tol
                    || std::abs(p.pos.y() - b.bottom()) <= tol;
                if (!nearX && !nearY) {
                    onEdges = false;
                    break;
                }
            }
            if (!onEdges)
                continue;
            int corners = 0;
            for (const QPointF &c : { b.topLeft(), b.topRight(), b.bottomLeft(), b.bottomRight() })
                for (const StrokePoint &p : s.points)
                    if (std::abs(p.pos.x() - c.x()) <= tol && std::abs(p.pos.y() - c.y()) <= tol) {
                        ++corners;
                        break;
                    }
            if (corners < 4)
                continue;
            out.push_back(toStage.mapRect(b));
        }
    };
    for (int i = 0; i < kArtLayerCount; ++i)
        consider(d->art[size_t(i)], i);
    for (const auto &[uid, art] : d->subArt)
        consider(art, -1);
    return out;
}

CameraPose cameraPoseFor(const Scene &scene, const QRectF &rect)
{
    CameraPose p;
    p.x = rect.center().x();
    p.y = rect.center().y();
    p.scale = std::max(rect.width() / std::max(1, scene.width), rect.height() / std::max(1, scene.height));
    return p;
}

bool keyCameraFrames(Document *doc, const QVector<QRectF> &rects, const QVector<int> &frames)
{
    const int n = int(std::min(rects.size(), frames.size()));
    if (!doc || n < 2)
        return false;
    QVector<CameraPose> poses;
    for (int i = 0; i < n; ++i)
        poses.push_back(cameraPoseFor(doc->scene(), rects[i]));
    doc->modifyCamera(QCoreApplication::translate("wp::Layout", "Camera Frames"),
        [&](LayerTransform &cam) {
            for (int i = 0; i < n; ++i) {
                const int f = std::max(0, frames[i]);
                cam.channel(Channel::PosX).setKey(f, poses[i].x);
                cam.channel(Channel::PosY).setKey(f, poses[i].y);
                cam.channel(Channel::ScaleX).setKey(f, poses[i].scale);
                cam.channel(Channel::ScaleY).setKey(f, poses[i].scale);
            }
        });
    return true;
}

} // namespace wp::layout

namespace {

const wp::sel::ItemSet *currentSelection(const wp::AppContext &c)
{
    if (!c.tools)
        return nullptr;
    auto *st = qobject_cast<wp::SelectTool *>(c.tools->tool(QStringLiteral("select")));
    return st && st->hasSelection() ? &st->selection() : nullptr;
}

} // namespace

WP_REGISTER_COMMAND({ "scene.layoutTemplate",
    QT_TRANSLATE_NOOP("wp::Commands", "Create Layout Template Layer"), "Scene", 300, {},
    [](const wp::AppContext &c) { wp::layout::createTemplateLayer(c.doc); },
    [](const wp::AppContext &c) { return c.doc != nullptr; } })

WP_REGISTER_COMMAND({ "scene.cameraFrames",
    QT_TRANSLATE_NOOP("wp::Commands", "Camera from Frame Rectangles..."), "Scene", 310, {},
    [](const wp::AppContext &c) {
        const QVector<QRectF> rects = wp::layout::findFrameRectangles(*c.doc, currentSelection(c));
        if (rects.size() < 2) {
            QMessageBox::information(c.window, QObject::tr("Camera from Frame Rectangles"),
                QObject::tr("Draw two or three rectangles (frames A, B, C) in the current "
                            "drawing, or select them, then run this command again."));
            return;
        }
        const int n = int(std::min<qsizetype>(rects.size(), 3));
        const int total = c.doc->scene().frameCount;
        const int cur = c.doc->currentFrame();
        QDialog dlg(c.window);
        dlg.setWindowTitle(QObject::tr("Camera from Frame Rectangles"));
        auto *form = new QFormLayout(&dlg);
        form->addRow(new QLabel(QObject::tr("Frame A is the current frame (%1). Choose the "
                                            "frames where the camera reaches B%2.")
                                    .arg(cur + 1)
                                    .arg(n == 3 ? QObject::tr(" and C") : QString()),
            &dlg));
        auto *b = new QSpinBox(&dlg);
        b->setRange(1, total);
        QSpinBox *cc = n == 3 ? new QSpinBox(&dlg) : nullptr;
        if (cc)
            cc->setRange(1, total);
        const int last = total;
        if (n == 3) {
            b->setValue(std::clamp(cur + 1 + (last - cur - 1) / 2, 1, total));
            if (cc)
                cc->setValue(last);
        } else {
            b->setValue(last);
        }
        form->addRow(QObject::tr("Frame B"), b);
        if (cc)
            form->addRow(QObject::tr("Frame C"), cc);
        auto *box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
        form->addRow(box);
        QObject::connect(box, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
        QObject::connect(box, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
        if (dlg.exec() != QDialog::Accepted)
            return;
        QVector<int> frames { cur, b->value() - 1 };
        if (cc)
            frames.push_back(cc->value() - 1);
        wp::layout::keyCameraFrames(c.doc, rects.mid(0, n), frames);
    },
    [](const wp::AppContext &c) { return c.doc && c.doc->currentDrawing(); } })
