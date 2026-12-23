#include "canvas/CameraPath.h"

#include "app/CommandRegistry.h"
#include "canvas/CanvasView.h"
#include "core/Document.h"

#include <QPainter>
#include <QPainterPath>
#include <QPolygonF>

#include <algorithm>
#include <utility>

namespace wp {
namespace {
    // At most `limit` entries spread evenly, keeping the first and last.
    QVector<int> spread(const QVector<int> &all, int limit)
    {
        if (all.size() <= limit)
            return all;
        QVector<int> out;
        for (int i = 0; i < limit; ++i)
            out.push_back(all[qsizetype(i) * (all.size() - 1) / (limit - 1)]);
        return out;
    }
}

QVector<int> cameraFieldFrames(const Scene &scene)
{
    // Every rectangle is stroked on every paint: keep them few.
    constexpr int limit = 48;
    QVector<int> moves, keys;
    QTransform previous;
    for (int frame = 0; frame < scene.frameCount; ++frame) {
        const auto camera = scene.cameraMatrixAt(frame);
        if (frame == 0 || camera != previous) {
            moves.push_back(frame);
            if (scene.camera.hasKeyAt(frame))
                keys.push_back(frame);
        }
        previous = camera;
    }
    QVector<int> out = spread(moves, limit) + spread(keys, limit);
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

// Cache stage-space geometry so repeated scrubs, pans and zooms do not
// evaluate all camera keys for every paint.
class CameraPath final : public QObject {
    Q_OBJECT
public:
    explicit CameraPath(CanvasView *view)
        : QObject(view)
    {
        auto *doc = view->document();
        auto dirty = [this] { m_dirty = true; };
        connect(doc, &Document::cameraChanged, this, dirty);
        connect(doc, &Document::sceneSettingsChanged, this, dirty);
        connect(doc, &Document::documentReset, this, dirty);
    }
    bool enabled = false;

    void draw(CanvasView &view, QPainter &p)
    {
        const auto &s = view.document()->scene();
        if (m_dirty) {
            m_path.clear();
            m_fields.clear();
            m_labels.clear();
            QTransform previous;
            const auto rect = s.cameraRect();
            for (const int frame : cameraFieldFrames(s)) {
                const auto camera = s.cameraMatrixAt(frame);
                m_fields.addPolygon(camera.map(QPolygonF(rect)));
                const auto addLine = [&](QPointF a, QPointF b) {
                    m_fields.moveTo(camera.map(a));
                    m_fields.lineTo(camera.map(b));
                };
                addLine({ rect.left(), 0 }, { rect.right(), 0 });
                addLine({ 0, rect.top() }, { 0, rect.bottom() });
            }
            for (int frame = 0; frame < s.frameCount; ++frame) {
                const auto camera = s.cameraMatrixAt(frame);
                const auto centre = camera.map(QPointF());
                if (frame == 0)
                    m_path.moveTo(centre);
                else if (camera != previous)
                    m_path.lineTo(centre);
                if (frame == 0 || frame == s.frameCount - 1 || s.camera.hasKeyAt(frame))
                    m_labels.append({ centre, frame + 1 });
                previous = camera;
            }
            m_dirty = false;
        }
        p.save();
        const auto t = view.stageToView();
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(QColor(77, 170, 255, 52), 1));
        p.drawPath(t.map(m_fields));
        p.setPen(QPen(QColor(255, 169, 48, 210), 1.8));
        p.drawPath(t.map(m_path));
        p.setBrush(QColor(255, 169, 48));
        QPointF previous;
        bool first = true;
        for (const auto &label : std::as_const(m_labels)) {
            const auto point = t.map(label.first);
            if (!first && QLineF(point, previous).length() < 32)
                continue;
            p.drawEllipse(point, 2.5, 2.5);
            p.drawText(point + QPointF(6, -5), QString::number(label.second));
            previous = point;
            first = false;
        }
        const auto current = s.cameraMatrixAt(view.document()->currentFrame()) * t;
        p.setPen(QPen(QColor(65, 204, 255), 1.6));
        p.setBrush(Qt::NoBrush);
        p.drawPolygon(current.map(QPolygonF(s.cameraRect())));
        p.drawEllipse(current.map(QPointF()), 5., 5.);
        p.restore();
    }

private:
    bool m_dirty = true;
    QPainterPath m_path, m_fields;
    QVector<QPair<QPointF, int>> m_labels;
};

void paintCameraPath(CanvasView &view, QPainter &p)
{
    if (auto *path = view.findChild<CameraPath *>(); path && path->enabled)
        path->draw(view, p);
}

WP_REGISTER_COMMAND({ "view.cameraPath",
    QT_TRANSLATE_NOOP("wp::Commands", "Camera Path and Fields"), "View", 256, { },
    [](const AppContext &c) {
        if (!c.canvas)
            return;
        auto *path = c.canvas->findChild<CameraPath *>();
        if (!path)
            path = new CameraPath(c.canvas);
        path->enabled = !path->enabled;
        c.canvas->update();
    },
    { },
    [](const AppContext &c) {
        const auto *path = c.canvas ? c.canvas->findChild<CameraPath *>() : nullptr;
        return path && path->enabled;
    } })
} // namespace wp
#include "CameraPath.moc"
