#include "app/space/SpaceWhere.h"

#include "app/space/SpaceDoc.h"
#include "canvas/CanvasView.h"
#include "comic/Panels.h"
#include "core/Document.h"
#include "core/Scene.h"

#include <QApplication>

#include <optional>

namespace wp::space {

namespace {

    // The visible part of the stage in the window of this document.
    std::optional<QRectF> seenStage(const Document &doc)
    {
        if (!qobject_cast<QApplication *>(QCoreApplication::instance()))
            return std::nullopt;
        for (const QWidget *top : QApplication::topLevelWidgets())
            for (const CanvasView *view : top->findChildren<CanvasView *>())
                if (view->document() == &doc && view->isVisible() && view->width() > 50
                    && view->height() > 50)
                    return view->viewToStage().mapRect(QRectF(view->rect()));
        return std::nullopt;
    }

    // Of the camera frame of a layer that lies like `layer`, or untransformed.
    QTransform toPicture(const Document &doc, Uid layer)
    {
        const Scene &s = doc.scene();
        const int frame = doc.currentFrame();
        if (const Layer *l = s.findLayer(layer))
            return pictureToStage(doc, *l, frame).inverted();
        return (QTransform::fromTranslate(-s.width / 2.0, -s.height / 2.0) * s.cameraMatrixAt(frame))
            .inverted();
    }

    bool large(const QRectF &r, const QRectF &whole)
    {
        return r.width() > whole.width() * 0.05 && r.height() > whole.height() * 0.05;
    }

    // Whether anything of the scene of `layer` shows inside `area`.
    bool shows(const Document &doc, const Layer &layer, const QRectF &area)
    {
        const auto space = posed(layer, doc.currentFrame());
        const WpSpaceView view = frameView({ doc.scene().width, doc.scene().height });
        bool any = false;
        for (const QJsonValue &v : objects(*space)) {
            const QJsonObject o = v.toObject();
            const QJsonArray box = o.value(QLatin1String("box")).toArray();
            if (box.isEmpty() || !o.value(QLatin1String("visible")).toBool())
                continue;
            any = true;
            QRectF on;
            for (int i = 0; i < 8; ++i) {
                const Vec a = vecOf(box.at(0)), b = vecOf(box.at(1));
                const Vec c { i & 1 ? b[0] : a[0], i & 2 ? b[1] : a[1], i & 4 ? b[2] : a[2] };
                double out[3];
                if (!wp_space_project(space->handle(), &view, "", c.data(), out))
                    continue;
                const QRectF dot(out[0] - 0.5, out[1] - 0.5, 1, 1);
                on = on.isNull() ? dot : on.united(dot);
            }
            if (on.intersects(area))
                return true;
        }
        return !any; // An empty scene takes whatever comes
    }

} // namespace

Uid targetPanel(const Document &doc)
{
    if (const Layer *current = doc.currentLayer())
        if (const Uid around = comic::panelAround(doc, current->uid))
            return around;
    if (const auto seen = seenStage(doc))
        return comic::panelAt(doc, seen->center());
    return 0;
}

QRectF targetArea(const Document &doc, Uid layer)
{
    const QRectF whole(0, 0, doc.scene().width, doc.scene().height);
    const QTransform back = toPicture(doc, layer);
    QRectF area = whole;
    if (const auto seen = seenStage(doc)) {
        const QRectF part = back.mapRect(*seen) & whole;
        if (large(part, whole))
            area = part;
    }
    Uid panel = layer ? comic::panelAround(doc, layer) : 0;
    if (!panel)
        panel = targetPanel(doc);
    if (const Layer *folder = doc.scene().findLayer(panel))
        if (const auto frame = comic::frameOf(*folder)) {
            const QRectF in = back.mapRect(folder->worldTransform(doc.currentFrame()).mapRect(frame->bounds()))
                & whole;
            if (large(in & area, whole))
                area &= in;
            else if (large(in, whole))
                area = in;
        }
    return area;
}

Uid layerForNew(Document &doc)
{
    const Uid there = activeLayer(doc);
    const Layer *l = doc.scene().findLayer(there);
    if (!l || objects(*posed(*l, doc.currentFrame())).isEmpty())
        return ensureLayer(doc);
    const Uid panel = targetPanel(doc);
    const bool elsewhere = (panel && comic::panelAround(doc, there) != panel)
        || (there != (doc.currentLayer() ? doc.currentLayer()->uid : 0)
            && !shows(doc, *l, targetArea(doc, there)));
    if (!elsewhere)
        return ensureLayer(doc);
    // Into the panel, under the layer that is drawn on there.
    if (panel && (!doc.currentLayer() || comic::panelAround(doc, doc.currentLayer()->uid) != panel))
        if (const Uid drawing = comic::drawingLayerOf(doc, panel))
            doc.setCurrentLayer(drawing);
    return addSpaceLayer(doc);
}

} // namespace wp::space
