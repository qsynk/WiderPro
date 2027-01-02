#include "tools/space/SpaceTool.h"

#include "app/Theme.h"
#include "app/space/SpaceInsert.h"
#include "app/space/SpaceWhere.h"
#include "app/space/SpaceMatch.h"
#include "canvas/CanvasView.h"
#include "core/Document.h"
#include "core/Scene.h"
#include "render/Space3D.h"
#include "tools/ToolManager.h"
#include "tools/ToolRegistry.h"
#include "tools/space/SpaceBar.h"
#include "widgets/OptionsForm.h"
#include "widgets/kit/Kit.h"

#include <QDateTime>
#include <QFileDialog>
#include <QKeyEvent>
#include <QMainWindow>
#include <QPainter>
#include <QPainterPath>

#include <algorithm>
#include <cmath>

namespace wp::space {

namespace {

    constexpr double kPi = 3.14159265358979323846;
    constexpr double kReach = 15; // Around a handle, for a pen
    constexpr double kStart = 3; // Before a press becomes a drag
    constexpr double kGizmo = 92; // Canvas pixels
    constexpr double kTwistRing = 38;

    const QColor kAxis[3] = { QColor(232, 80, 72), QColor(96, 176, 72), QColor(72, 128, 232) };

    double distanceTo(const QPointF &p, const QPointF &a, const QPointF &b)
    {
        const QPointF d = b - a;
        const double l = QPointF::dotProduct(d, d);
        const double t = l > 0 ? std::clamp(QPointF::dotProduct(p - a, d) / l, 0.0, 1.0) : 0;
        return QLineF(p, a + d * t).length();
    }

    double angleAt(const QPointF &centre, const QPointF &p)
    {
        return std::atan2(p.y() - centre.y(), p.x() - centre.x()) * 180 / kPi;
    }

    double snapped(double v, double step) { return std::round(v / step) * step; }

    QString num(double v) { return QString::number(std::abs(v) < 1e-9 ? 0 : v, 'g', 9); }

} // namespace

SpaceTool::SpaceTool()
{
    m_rest.setSingleShot(true);
    m_rest.setInterval(160);
    connect(&m_rest, &QTimer::timeout, this, [this] { askPicture(false); });
    connect(&m_live, &Live::ready, this, &SpaceTool::pictureReady);
    // A slider that never says it is done still ends up in the drawing.
    m_previewEnd.setSingleShot(true);
    m_previewEnd.setInterval(900);
    connect(&m_previewEnd, &QTimer::timeout, this, &SpaceTool::commitPreview);
}

SpaceTool::~SpaceTool()
{
    delete m_bar;
}

SpaceTool *SpaceTool::of(ToolManager *tools)
{
    return tools ? qobject_cast<SpaceTool *>(tools->tool(QStringLiteral("space"))) : nullptr;
}

void SpaceTool::activate()
{
    Document *doc = document();
    if (const Uid there = activeLayer(*doc))
        doc->setCurrentLayer(there);
    const auto changed = [this] {
        refresh();
        requestRepaint();
    };
    const auto moved = [this, changed] {
        // Another frame or another scene: what was being dragged is gone.
        cancel();
        changed();
    };
    m_connections << connect(doc, &Document::layerChanged, this, changed)
                  << connect(doc, &Document::layersChanged, this, changed)
                  << connect(doc, &Document::currentLayerChanged, this, changed)
                  << connect(doc, &Document::currentFrameChanged, this, moved)
                  << connect(doc, &Document::documentReset, this, [this, moved] {
                         m_object = 0;
                         m_bone.clear();
                         m_free.reset();
                         moved();
                     })
                  << connect(canvas(), &CanvasView::viewChanged, this, [this] {
                         if (m_free)
                             freeChanged(false);
                     });
    if (!m_bar)
        m_bar = new SpaceBar(*this);
    m_bar->attach(canvas());
    refresh();
    requestRepaint();
}

void SpaceTool::deactivate()
{
    cancel();
    for (const auto &c : std::as_const(m_connections))
        disconnect(c);
    m_connections.clear();
    m_free.reset();
    m_freeImage = {};
    m_readout.clear();
    delete m_bar;
    // Which tool follows is known only afterwards.
    QTimer::singleShot(0, this, &SpaceTool::leaveForDrawing);
}

// A 3D layer cannot be drawn on: going to a drawing tool goes on to the layer
// above it, so that one draws over the picture straight away.
void SpaceTool::leaveForDrawing()
{
    Document *doc = document();
    const Tool *next = toolManager() ? toolManager()->currentTool() : nullptr;
    if (!doc || !next || next == this
        || (next->category() != Category::Drawing && next->category() != Category::InkPaint
            && next->category() != Category::Shapes))
        return;
    Layer *current = doc->currentLayer();
    if (!isSpaceLayer(current) || !current->parent)
        return;
    const auto &siblings = current->parent->children;
    for (int i = current->indexInParent() - 1; i >= 0; --i) {
        const Layer *l = siblings[size_t(i)].get();
        if (l->isDrawingLayer() && l->visible && !l->locked) {
            doc->setCurrentLayer(l->uid);
            return;
        }
    }
    Layer *made = doc->addLayer(LayerType::Drawing, tr("Over 3D"), current->parent->uid,
        current->indexInParent());
    if (made) {
        doc->setCurrentLayer(made->uid);
        showMessage(tr("You now draw on a new layer over the 3D picture."), 4000);
    }
}

Uid SpaceTool::layer() const
{
    return document() ? activeLayer(*document()) : 0;
}

QSize SpaceTool::frameSize() const
{
    return { document()->scene().width, document()->scene().height };
}

QTransform SpaceTool::pictureToView() const
{
    const Layer *l = document()->scene().findLayer(m_layer);
    if (!l) {
        const Scene &s = document()->scene();
        return QTransform::fromTranslate(-s.width / 2.0, -s.height / 2.0)
            * s.cameraMatrixAt(document()->currentFrame()) * canvas()->stageToView();
    }
    return space::pictureToStage(*document(), *l, document()->currentFrame()) * canvas()->stageToView();
}

double SpaceTool::pictureScale() const
{
    const QTransform t = pictureToView();
    const double shown = std::sqrt(std::abs(t.determinant())) * canvas()->devicePixelRatioF();
    const QSize f = frameSize();
    const double most = 4096.0 / std::max(1, std::max(f.width(), f.height()));
    return std::clamp(std::isfinite(shown) ? shown : 1.0, 1.0 / 64, most);
}

void SpaceTool::refresh()
{
    Document *doc = document();
    const Uid now = activeLayer(*doc);
    if (now != m_layer) {
        m_layer = now;
        m_object = 0;
        m_bone.clear();
        m_posed.reset();
    }
    const Layer *l = doc->scene().findLayer(m_layer);
    if (isSpaceLayer(l)) {
        const quint64 revision = l->generator.space->revision();
        const QString values = space3dValues(l->generator, doc->currentFrame());
        const bool changed = !m_posed || revision != m_seenRevision || values != m_seenValues;
        if (changed) {
            m_seenRevision = revision;
            m_seenValues = values;
            m_posed = posed(*l, doc->currentFrame());
        }
        auto shown = m_gesture.working ? std::shared_ptr<const Scene3D>(m_gesture.working) : m_posed;
        m_scene.set(std::move(shown), frameSize(), pictureToView(), m_free);
        if (changed) {
            if (m_object && !m_scene.item(m_object))
                m_object = 0, m_bone.clear();
            // The only thing there is the one meant.
            if (!m_object && m_scene.items().size() == 1)
                m_object = m_scene.items().first().id;
            if (m_free)
                freeChanged(false);
            emit sceneShownChanged();
        }
    } else {
        const bool had = m_posed != nullptr;
        m_posed.reset();
        m_scene.set(nullptr, frameSize(), pictureToView(), m_free);
        if (had)
            emit sceneShownChanged();
    }
}

const SceneView &SpaceTool::scene()
{
    refresh();
    return m_scene;
}

void SpaceTool::choose(int object, const QString &bone)
{
    if (m_object == object && m_bone == bone)
        return;
    m_object = object;
    m_bone = bone;
    emit sceneShownChanged();
    emit optionsChanged();
    requestRepaint();
}

void SpaceTool::setMode(Mode mode)
{
    cancel();
    m_knife = false;
    m_matching = false;
    m_matchLines.clear();
    m_mode = mode;
    emit optionsChanged();
    emit sceneShownChanged();
    requestRepaint();
}

void SpaceTool::setGrid(bool on)
{
    m_grid = on;
    emit optionsChanged();
    requestRepaint();
}

void SpaceTool::setSnap(bool on)
{
    m_snap = on;
    emit optionsChanged();
}

void SpaceTool::setAxes(Space axes)
{
    m_axes = axes;
    emit optionsChanged();
    requestRepaint();
}

void SpaceTool::setPivot(Pivot pivot)
{
    m_pivot = pivot;
    emit optionsChanged();
    requestRepaint();
}

void SpaceTool::setFreeView(bool on)
{
    if (on == isFreeView())
        return;
    cancel();
    refresh();
    if (on && m_scene.space()) {
        m_free = m_scene.camera();
        freeChanged(false);
        showMessage(tr("Looking around freely. The picture of the page stays as it is."), 4000);
    } else {
        m_free.reset();
        m_freeImage = {};
    }
    m_posed.reset();
    refresh();
    emit optionsChanged();
    requestRepaint();
}

void SpaceTool::freeChanged(bool draft)
{
    if (!m_free || !m_posed)
        return;
    const double scale = pictureScale() * (draft ? 0.5 : 1.0);
    const QSize f = frameSize();
    Live::Wish wish;
    wish.space = m_posed;
    m_scene.set(m_posed, frameSize(), pictureToView(), m_free);
    wish.view = m_scene.engineView();
    wish.view.width = std::max(1, qRound(f.width() * scale));
    wish.view.height = std::max(1, qRound(f.height() * scale));
    wish.view.line_scale = scale;
    wish.view.flags = draft ? WP_VIEW_DRAFT : 0;
    // The engine takes the camera from the view; lengths are in frame pixels.
    wish.tag = ++m_wish;
    m_live.ask(wish);
}

void SpaceTool::setCamera(const Camera &c, const QString &text, const QString &mergeKey)
{
    if (m_free) {
        m_free = c;
        freeChanged(false);
        refresh();
        requestRepaint();
        return;
    }
    QString error;
    edit(*document(), m_layer,
        QStringLiteral("cam eye=%1 target=%2").arg(commas(c.eye), commas(c.target)), text, &error,
        mergeKey);
}

void SpaceTool::startMatch()
{
    cancel();
    setFreeView(false);
    m_matching = true;
    m_matchLines.clear();
    showMessage(tr("Draw two lines along one wall or row of your drawing, then two along the other. Esc stops."), 8000);
    requestRepaint();
}

void SpaceTool::lookFrom(double azimuth, double elevation)
{
    cancel();
    refresh();
    if (!m_scene.space())
        return;
    Camera c = m_scene.camera();
    c.orbit(azimuth, elevation, c.distance());
    setCamera(c, tr("Turn the View"), QStringLiteral("space-view-%1").arg(++m_serial));
}

void SpaceTool::frameChosen()
{
    cancel();
    refresh();
    if (!m_scene.space())
        return;
    const QString script = framingScript(*m_scene.space(), frameSize(), m_object, nullptr, nullptr, 0.86,
        m_free ? QRectF() : targetArea(*document(), m_layer));
    if (script.isEmpty())
        return;
    if (m_free) {
        auto copy = m_scene.space()->edited(script);
        if (!copy)
            return;
        const QJsonObject c = outline(*copy).value(QLatin1String("camera")).toObject();
        m_free->eye = vecOf(c.value(QLatin1String("eye")));
        m_free->target = vecOf(c.value(QLatin1String("target")));
        freeChanged(false);
        refresh();
        requestRepaint();
        return;
    }
    edit(*document(), m_layer, script, tr("Frame Object"));
}

// --- Gestures ------------------------------------------------------------------

Vec SpaceTool::pivotOf(const Item &item) const
{
    if (m_pivot == Pivot::World)
        return { 0, 0, 0 };
    const Frame parent = m_scene.world(item.parent);
    const Vec origin = parent.point(item.pos);
    if (m_pivot == Pivot::Middle && item.boxed)
        return (item.low + item.high) * 0.5;
    return origin;
}

Vec SpaceTool::handleAxis(Handle handle, const Item &item) const
{
    return handleAxisIn(m_scene, handle, item);
}

Vec SpaceTool::handleAxisIn(const SceneView &scene, Handle handle, const Item &item) const
{
    const int i = handle == Handle::X ? 0 : handle == Handle::Y ? 1 : 2;
    // Sizes are always along the object's own axes.
    if (m_axes == Space::Local || m_mode == Mode::Size)
        return scene.world(item.id).axis(i);
    return { i == 0 ? 1.0 : 0.0, i == 1 ? 1.0 : 0.0, i == 2 ? 1.0 : 0.0 };
}

double SpaceTool::gizmoLength(const Vec &origin) const
{
    return kGizmo * kit::scale() / m_scene.pixelsPerMetre(origin);
}

SpaceTool::Handle SpaceTool::handleAt(const QPointF &at)
{
    const Item *item = m_scene.item(m_object);
    if (!item || m_mode == Mode::Pose || m_mode == Mode::Shape)
        return Handle::None;
    const Vec origin = pivotOf(*item);
    const auto centre = m_scene.project(origin);
    if (!centre)
        return Handle::None;
    const double reach = kReach * kit::scale();
    const double length = gizmoLength(origin);
    Handle best = Handle::None;
    double nearest = reach;
    for (const Handle h : { Handle::X, Handle::Y, Handle::Z }) {
        const Vec axis = handleAxis(h, *item);
        double d = 1e9;
        if (m_mode == Mode::Turn) {
            const Vec u = normalised(cross(axis, std::abs(axis[1]) < 0.9 ? Vec { 0, 1, 0 } : Vec { 1, 0, 0 }));
            const Vec v = cross(axis, u);
            std::optional<QPointF> last;
            for (int k = 0; k <= 48; ++k) {
                const double a = k * 2 * kPi / 48;
                const auto p = m_scene.project(origin + (u * std::cos(a) + v * std::sin(a)) * (length * 0.8));
                if (p && last)
                    d = std::min(d, distanceTo(at, *last, *p));
                last = p;
            }
        } else if (const auto end = m_scene.project(origin + axis * length)) {
            d = distanceTo(at, *centre + (*end - *centre) * 0.22, *end);
        }
        if (d < nearest)
            nearest = d, best = h;
    }
    const double free = QLineF(at, *centre).length();
    if (m_mode == Mode::Turn) {
        if (best == Handle::None && std::abs(free - kGizmo * kit::scale()) < reach)
            return Handle::Free; // The outer ring: about the way one looks
        return best;
    }
    return free < reach ? Handle::Free : best;
}

std::optional<QPointF> SpaceTool::handleInView(Handle handle)
{
    refresh();
    const Item *item = m_scene.item(m_object);
    if (!item)
        return std::nullopt;
    const Vec origin = pivotOf(*item);
    if (handle == Handle::Free && m_mode != Mode::Turn)
        return m_scene.project(origin);
    if (handle == Handle::Free) {
        const auto c = m_scene.project(origin);
        return c ? std::optional<QPointF>(*c + QPointF(kGizmo * kit::scale(), 0)) : std::nullopt;
    }
    const Vec axis = handleAxis(handle, *item);
    if (m_mode == Mode::Turn) {
        const Vec u = normalised(cross(axis, std::abs(axis[1]) < 0.9 ? Vec { 0, 1, 0 } : Vec { 1, 0, 0 }));
        // Between the places where the rings cross.
        const Vec v = cross(axis, u);
        return m_scene.project(origin + (u + v) * (gizmoLength(origin) * 0.8 / std::sqrt(2.0)));
    }
    return m_scene.project(origin + axis * gizmoLength(origin));
}

const Joint *SpaceTool::jointAt(const QPointF &at)
{
    const Joint *best = nullptr;
    double nearest = kReach * kit::scale();
    for (const Joint &j : m_scene.joints()) {
        const auto p = m_scene.project(j.at);
        if (!p)
            continue;
        double d = QLineF(at, *p).length();
        // Where they lie on each other, the chosen figure's is meant.
        if (j.object != m_object)
            d += 4;
        if (d < nearest)
            nearest = d, best = &j;
    }
    return best;
}

std::optional<QPointF> SpaceTool::jointInView(const QString &bone)
{
    refresh();
    for (const Joint &j : m_scene.joints())
        if ((j.human == bone || j.name == bone) && (!m_object || j.object == m_object))
            return m_scene.project(j.at);
    return std::nullopt;
}

void SpaceTool::beginGesture(Drag drag, const QPointF &at)
{
    const Layer *l = document()->scene().findLayer(m_layer);
    if (!isSpaceLayer(l) || !m_posed)
        return;
    m_gesture = {};
    m_gesture.drag = drag;
    m_gesture.press = m_gesture.at = at;
    m_gesture.base = m_posed;
    m_gesture.shown = l->generator.space->revision();
    m_gesture.values = space3dValues(l->generator, document()->currentFrame());
    m_gesture.camera = m_scene.camera();
    m_typed.clear();
    m_readout.clear();
    ++m_serial;
    m_wishFrom = m_wish + 1;
}

void SpaceTool::preview(const QString &script, const QString &text)
{
    if (!canvas())
        return;
    if (m_gesture.drag != Drag::Panel) {
        cancel();
        refresh();
        beginGesture(Drag::Panel, {});
        if (m_gesture.drag != Drag::Panel)
            return;
    }
    m_gesture.moved = true;
    m_gesture.label = text;
    show(script);
    m_previewEnd.start();
}

void SpaceTool::commitPreview()
{
    m_previewEnd.stop();
    if (m_gesture.drag == Drag::Panel) {
        finishGesture();
        requestRepaint();
    }
}

void SpaceTool::press(const ToolEvent &e)
{
    commitPreview();
    cancel();
    refresh();
    const QPointF at = e.viewPos;
    const bool other = e.button == Qt::RightButton || (e.modifiers & Qt::AltModifier);
    if (offersNew()) {
        for (const auto &[kind, box] : emptyButtons()) {
            if (!box.contains(at))
                continue;
            if (kind == QLatin1String("file")) {
                auto *window = qobject_cast<QMainWindow *>(canvas()->window());
                const QStringList paths
                    = QFileDialog::getOpenFileNames(window, tr("Add 3D Model"), {}, modelFilter());
                importModels({ document(), toolManager(), canvas(), nullptr, window }, paths);
            } else {
                QString error;
                if (!insertShape(*document(), kind, &error))
                    showMessage(error);
                refresh();
            }
            requestRepaint();
            return;
        }
        if (!m_scene.space())
            return;
    }
    if (const int face = cubeFace(at); face >= 0) {
        static const double sides[6][2] = { { 0, 0 }, { 180, 0 }, { 90, 0 }, { -90, 0 }, { 0, 89.9 }, { 0, -89.9 } };
        // The side already shown: back to the usual view from in front.
        lookFrom(sides[face][0], sides[face][1]);
        return;
    }
    if (other) {
        beginGesture(Drag::Orbit, at);
        return;
    }
    if (m_matching && !other) {
        beginGesture(Drag::Match, at);
        return;
    }
    if (m_mode == Mode::Shape && pressShape(e))
        return;
    if (m_mode == Mode::Pose && !m_bone.isEmpty()) {
        // Round the chosen joint: a ring to turn it by.
        if (const Joint *j = m_scene.joint(m_object, m_bone))
            if (const auto p = m_scene.project(j->at);
                p && std::abs(QLineF(*p, at).length() - kTwistRing * kit::scale()) < 9 * kit::scale()) {
                beginGesture(Drag::Twist, at);
                m_gesture.joint = *j;
                m_gesture.angle = angleAt(*p, at);
                return;
            }
    }
    if (const Handle h = handleAt(at); h != Handle::None) {
        beginGesture(Drag::Gizmo, at);
        const Item *item = m_scene.item(m_object);
        m_gesture.handle = h;
        m_gesture.item = *item;
        m_gesture.anchor = pivotOf(*item);
        if (const auto c = m_scene.project(m_gesture.anchor))
            m_gesture.angle = angleAt(*c, at);
        return;
    }
    if (m_mode == Mode::Pose)
        if (const Joint *j = jointAt(at)) {
            const Joint joint = *j;
            choose(joint.object, joint.name);
            beginGesture(Drag::Joint, at);
            m_gesture.joint = joint;
            m_gesture.anchor = joint.at;
            return;
        }
    if (e.modifiers & Qt::ShiftModifier) {
        beginGesture(Drag::Pan, at);
        return;
    }
    if (e.modifiers & Qt::ControlModifier) {
        beginGesture(Drag::Dolly, at);
        return;
    }
    WpHit hit {};
    if (m_mode != Mode::Shape && m_scene.pick(at, hit)) {
        choose(int(hit.object));
        beginGesture(Drag::Body, at);
        if (const Item *item = m_scene.item(m_object)) {
            m_gesture.item = *item;
            m_gesture.anchor = { hit.point[0], hit.point[1], hit.point[2] };
        }
        return;
    }
    beginGesture(Drag::Orbit, at);
}

void SpaceTool::move(const ToolEvent &e)
{
    if (m_gesture.drag == Drag::None)
        return;
    if (!m_gesture.moved && QLineF(m_gesture.press, e.viewPos).length() < kStart)
        return;
    m_gesture.moved = true;
    m_gesture.at = e.viewPos;
    apply(e);
}

// What the drag says, as operations on the scene as it was at the press.
void SpaceTool::apply(const ToolEvent &e)
{
    Gesture &g = m_gesture;
    const QPointF at = g.at, delta = at - g.press;
    const bool snap = m_snap || (e.modifiers & Qt::ControlModifier && g.drag != Drag::Dolly);
    bool typed = false;
    const double value = m_typed.toDouble(&typed);
    // Rays and points are those of the scene as the press found it.
    SceneView before;
    before.set(g.base, frameSize(), pictureToView(), m_free);
    if (applyShape(e))
        return;

    if (g.drag == Drag::Match) {
        requestRepaint();
        return;
    }
    switch (g.drag) {
    case Drag::Orbit:
    case Drag::Pan:
    case Drag::Dolly: {
        Camera c = g.camera;
        if (g.drag == Drag::Orbit) {
            double az = c.azimuth() - delta.x() * 0.4, el = c.elevation() + delta.y() * 0.4;
            if (snap)
                az = snapped(az, 15), el = snapped(el, 15);
            c.orbit(az, el, c.distance());
            m_readout = tr("%1°, %2° up").arg(std::lround(c.azimuth())).arg(std::lround(c.elevation()));
        } else if (g.drag == Drag::Pan) {
            const double ppm = before.pixelsPerMetre(c.target);
            const Vec shift = c.right() * (-delta.x() / ppm) + c.up() * (delta.y() / ppm);
            c.eye = c.eye + shift;
            c.target = c.target + shift;
            m_readout.clear();
        } else {
            c.orbit(c.azimuth(), c.elevation(), c.distance() * std::pow(1.006, delta.y()));
            m_readout = tr("%1 m away").arg(c.distance(), 0, 'f', 2);
        }
        if (m_free) {
            m_free = c;
            freeChanged(true);
            m_rest.start();
            requestRepaint();
            return;
        }
        show(QStringLiteral("cam eye=%1 target=%2").arg(commas(c.eye), commas(c.target)));
        return;
    }
    case Drag::Joint: {
        // In the plane through the joint that faces the eye.
        const Vec normal = g.camera.forward();
        const auto from = before.onPlane(g.press, g.anchor, normal), to = before.onPlane(at, g.anchor, normal);
        if (!from || !to)
            return;
        const Vec target = g.anchor + (*to - *from);
        m_readout.clear();
        show(QStringLiteral("grab %1 %2 %3")
                 .arg(g.joint.object)
                 .arg(quoted(g.joint.name), words(target)));
        return;
    }
    case Drag::Twist: {
        const auto centre = before.project(g.joint.at);
        if (!centre)
            return;
        double turned = angleAt(*centre, at) - g.angle;
        turned = std::remainder(turned, 360.0);
        if (typed)
            turned = value;
        else if (snap)
            turned = snapped(turned, 15);
        m_readout = tr("Turn %1°").arg(std::lround(turned));
        show(QStringLiteral("spin %1 %2 %3 %4")
                 .arg(g.joint.object)
                 .arg(quoted(g.joint.name), words(g.camera.forward()), num(turned)));
        return;
    }
    case Drag::Body: {
        // Over the floor; with Alt, up and down.
        const bool upright = e.modifiers & Qt::AltModifier
            || std::abs(g.camera.forward()[1]) < 0.06;
        const Vec normal = upright ? normalised({ g.camera.forward()[0], 0, g.camera.forward()[2] })
                                   : Vec { 0, 1, 0 };
        const auto from = before.onPlane(g.press, g.anchor, normal), to = before.onPlane(at, g.anchor, normal);
        if (!from || !to)
            return;
        Vec d = *to - *from;
        if (e.modifiers & Qt::AltModifier)
            d = { 0, d[1], 0 };
        else if (upright)
            d[1] = 0; // Seen level: sideways only
        if (length(d) > g.camera.distance() * 4)
            d = d * (g.camera.distance() * 4 / length(d));
        if (snap)
            d = { snapped(d[0], 0.1), snapped(d[1], 0.1), snapped(d[2], 0.1) };
        m_readout = tr("%1 m").arg(length(d), 0, 'f', 2);
        const Vec local = before.world(g.item.parent).inverse().dir(d);
        show(QStringLiteral("xf %1 pos=%2").arg(g.item.id).arg(commas(g.item.pos + local)));
        return;
    }
    case Drag::Gizmo: {
        const Frame parent = before.world(g.item.parent), back = parent.inverse();
        const Vec origin = parent.point(g.item.pos);
        const auto centre = before.project(g.anchor);
        if (!centre)
            return;
        if (m_mode == Mode::Move) {
            Vec d {};
            if (g.handle == Handle::Free) {
                const Vec normal = g.camera.forward();
                const auto from = before.onPlane(g.press, g.anchor, normal), to = before.onPlane(at, g.anchor, normal);
                if (!from || !to)
                    return;
                d = *to - *from;
                if (snap)
                    d = { snapped(d[0], 0.1), snapped(d[1], 0.1), snapped(d[2], 0.1) };
                m_readout = tr("%1 m").arg(length(d), 0, 'f', 2);
            } else {
                const Vec axis = handleAxisIn(before, g.handle, g.item);
                const double length = gizmoLength(g.anchor);
                const auto end = before.project(g.anchor + axis * length);
                if (!end)
                    return;
                const QPointF along = *end - *centre;
                const double l = QPointF::dotProduct(along, along);
                if (l < 1)
                    return; // Seen end on
                double t = QPointF::dotProduct(delta, along) / l * length;
                if (typed)
                    t = value;
                else if (snap)
                    t = snapped(t, 0.1);
                d = axis * t;
                m_readout = tr("%1 m").arg(t, 0, 'f', 2);
            }
            show(QStringLiteral("xf %1 pos=%2").arg(g.item.id).arg(commas(g.item.pos + back.dir(d))));
        } else if (m_mode == Mode::Turn) {
            const Vec axis = g.handle == Handle::Free ? g.camera.forward() * -1.0 : handleAxisIn(before, g.handle, g.item);
            double turned = std::remainder(angleAt(*centre, at) - g.angle, 360.0);
            // Anticlockwise on the screen is positive about an axis that
            // points to the eye.
            if (dot(axis, g.camera.eye - g.anchor) > 0)
                turned = -turned;
            if (typed)
                turned = value;
            else if (snap)
                turned = snapped(turned, 15);
            m_readout = tr("Turn %1°").arg(std::lround(turned));
            const Frame turn = Frame::turn(axis, turned);
            const Frame own = Frame::trs({}, g.item.rot, { 1, 1, 1 });
            const Frame local = back.turnOnly().then(turn).then(parent.turnOnly()).then(own);
            const Vec pos = back.point(g.anchor + turn.dir(origin - g.anchor));
            show(QStringLiteral("xf %1 rot=%2 pos=%3").arg(g.item.id).arg(commas(local.euler()), commas(pos)));
        } else {
            const double start = std::max(8.0, QLineF(*centre, g.press).length());
            Vec scale = g.item.scl;
            double factor = 1;
            if (g.handle == Handle::Free) {
                factor = g.press == at ? 1 : std::max(0.01, 1 + (delta.x() - delta.y()) / (kGizmo * 2));
            } else {
                const Vec axis = handleAxisIn(before, g.handle, g.item);
                const auto end = before.project(g.anchor + axis * gizmoLength(g.anchor));
                if (!end)
                    return;
                const QPointF along = (*end - *centre) / std::max(1.0, QLineF(*centre, *end).length());
                factor = std::max(0.01, 1 + QPointF::dotProduct(delta, along) / start);
            }
            if (typed && value > 0)
                factor = value;
            else if (snap)
                factor = std::max(0.1, snapped(factor, 0.1));
            m_readout = tr("× %1").arg(factor, 0, 'f', 2);
            Vec pos = origin;
            if (g.handle == Handle::Free) {
                scale = scale * factor;
                pos = g.anchor + (origin - g.anchor) * factor;
            } else {
                const int i = g.handle == Handle::X ? 0 : g.handle == Handle::Y ? 1 : 2;
                scale[i] *= factor;
                const Vec axis = handleAxisIn(before, g.handle, g.item);
                pos = origin + axis * (dot(origin - g.anchor, axis) * (factor - 1));
            }
            show(QStringLiteral("xf %1 scl=%2 pos=%3").arg(g.item.id).arg(commas(scale), commas(back.point(pos))));
        }
        return;
    }
    default:
        return;
    }
}

void SpaceTool::show(const QString &script)
{
    Gesture &g = m_gesture;
    QString error;
    auto next = g.base->edited(script, &error);
    if (!next) {
        showMessage(error);
        return;
    }
    g.working = std::move(next);
    m_scene.set(g.working, frameSize(), pictureToView(), m_free);
    askPicture(true);
    m_rest.start();
    requestRepaint();
}

// The picture of what is being dragged, or of what was just let go.
void SpaceTool::askPicture(bool draft)
{
    std::shared_ptr<const Scene3D> space = m_gesture.working;
    if (m_free) {
        freeChanged(draft);
        return;
    }
    if (!space)
        return;
    const double full = pictureScale();
    const double scale = full * (draft ? 0.5 : 1.0);
    const QSize f = frameSize();
    Live::Wish wish;
    wish.space = space;
    wish.view = frameView({ std::max(1, qRound(f.width() * scale)), std::max(1, qRound(f.height() * scale)) });
    wish.view.line_scale = scale;
    wish.view.flags = draft ? WP_VIEW_DRAFT : 0;
    wish.tag = ++m_wish;
    m_awaiting = true;
    m_live.ask(wish);
}

void SpaceTool::pictureReady(const QImage &picture, bool draft, quint64 tag)
{
    if (tag == m_wish)
        m_awaiting = false;
    if (m_free) {
        m_freeImage = picture;
        requestRepaint();
        return;
    }
    if (tag < m_wishFrom)
        return; // Of a gesture that is over
    Document *doc = document();
    if (m_gesture.drag != Drag::None && m_gesture.working) {
        m_lastDraft = picture;
        setSpace3DStandIn(m_gesture.shown, m_gesture.values, picture, draft);
    } else if (m_standRevision) {
        setSpace3DStandIn(m_standRevision, m_standValues, picture, draft);
        if (!draft)
            m_standRevision = 0;
    } else {
        return;
    }
    doc->notifyLayerChanged(m_layer);
}

void SpaceTool::finishGesture()
{
    Gesture g = std::move(m_gesture);
    m_gesture = {};
    m_rest.stop();
    m_readout.clear();
    m_typed.clear();
    m_live.forget();
    m_wishFrom = m_wish + 1;
    m_awaiting = false;
    Document *doc = document();
    if (!g.working) {
        clearSpace3DStandIn(g.shown);
        return;
    }
    static const char *const names[] = { "", "", QT_TR_NOOP("Turn the View"), QT_TR_NOOP("Move the View"),
        QT_TR_NOOP("Move the View"), QT_TR_NOOP("Pose"), QT_TR_NOOP("Turn Joint"), QT_TR_NOOP("Move Object"),
        QT_TR_NOOP("Transform Object"), "", QT_TR_NOOP("Move Parts"), "", QT_TR_NOOP("Knife Cut"),
        QT_TR_NOOP("Sculpt"), "" };
    const std::shared_ptr<Scene3D> kept = std::move(g.working);
    const quint64 revision = kept->revision();
    commit(*doc, m_layer, kept, g.drag == Drag::Panel ? g.label : tr(names[int(g.drag)]), g.mergeKey);
    if (!g.mergeKey.isEmpty())
        m_stepResult = revision;
    const Layer *l = doc->scene().findLayer(m_layer);
    if (isSpaceLayer(l)) {
        // The draft stands in until the full picture of the new scene is done.
        m_standRevision = revision;
        m_standValues = space3dValues(l->generator, doc->currentFrame());
        if (!m_lastDraft.isNull())
            setSpace3DStandIn(m_standRevision, m_standValues, m_lastDraft, true);
        const double scale = pictureScale();
        const QSize f = frameSize();
        Live::Wish wish;
        wish.space = kept;
        wish.view = frameView({ std::max(1, qRound(f.width() * scale)), std::max(1, qRound(f.height() * scale)) });
        wish.view.line_scale = scale;
        wish.tag = ++m_wish;
        m_awaiting = true;
        m_live.ask(wish);
    }
    m_lastDraft = {};
    clearSpace3DStandIn(g.shown);
    refresh();
    emit sceneShownChanged();
}

void SpaceTool::release(const ToolEvent &e)
{
    if (m_gesture.drag == Drag::None)
        return;
    const Gesture &g = m_gesture;
    if (releaseShape(e))
        return;
    if (g.drag == Drag::Match) {
        const QTransform toStage = canvas()->stageToView().inverted();
        const QLineF drawn(toStage.map(g.press), toStage.map(e.viewPos));
        const bool longEnough = QLineF(g.press, e.viewPos).length() > 20;
        m_gesture = {};
        if (longEnough)
            m_matchLines << drawn;
        if (m_matchLines.size() == 4) {
            m_matching = false;
            QString error;
            if (!matchCamera(*document(), m_layer, m_matchLines, &error))
                showMessage(error, 6000);
            m_matchLines.clear();
            refresh();
        }
        requestRepaint();
        return;
    }
    if (!g.moved && g.drag == Drag::Orbit)
        choose(0);
    finishGesture();
    requestRepaint();
}

void SpaceTool::cancel()
{
    m_rest.stop();
    m_previewEnd.stop();
    const bool dragging = m_gesture.drag != Drag::None;
    const quint64 shown = m_gesture.shown;
    const bool changed = m_gesture.working != nullptr;
    const Camera camera = m_gesture.camera;
    const bool view = m_gesture.drag == Drag::Orbit || m_gesture.drag == Drag::Pan || m_gesture.drag == Drag::Dolly;
    m_gesture = {};
    m_readout.clear();
    m_typed.clear();
    m_lastDraft = {};
    if (!dragging)
        return;
    m_live.forget();
    m_wishFrom = m_wish + 1;
    m_awaiting = false;
    if (m_free && view) {
        m_free = camera;
        freeChanged(false);
    }
    if (changed && document()) {
        clearSpace3DStandIn(shown);
        document()->notifyLayerChanged(m_layer);
    }
    refresh();
    requestRepaint();
}

bool SpaceTool::isSettling() const
{
    return m_live.busy() || m_awaiting || m_rest.isActive();
}

void SpaceTool::hover(const ToolEvent &e)
{
    refresh();
    const int face = cubeFace(e.viewPos);
    const Handle handle = handleAt(e.viewPos);
    const Joint *j = m_mode == Mode::Pose ? jointAt(e.viewPos) : nullptr;
    const QString bone = j ? j->name : QString();
    const int object = j ? j->object : 0;
    if (face != m_hoverFace || handle != m_hoverHandle || bone != m_hoverBone || object != m_hoverObject) {
        m_hoverFace = face;
        m_hoverHandle = handle;
        m_hoverBone = bone;
        m_hoverObject = object;
        requestRepaint();
    }
    if (m_mode == Mode::Shape && m_brush != Brush::None) {
        m_gesture.at = e.viewPos;
        requestRepaint();
    }
    canvas()->setCursor(m_mode == Mode::Shape && (m_brush != Brush::None || m_knife) ? Qt::CrossCursor
            : j || handle != Handle::None ? Qt::OpenHandCursor
            : face >= 0                             ? Qt::PointingHandCursor
                                                    : Qt::ArrowCursor);
}

bool SpaceTool::wheel(const ToolEvent &e, double steps)
{
    if (e.modifiers & Qt::ControlModifier)
        return false; // The page is zoomed
    refresh();
    if (!m_scene.space() || m_scene.items().isEmpty() || m_gesture.drag != Drag::None)
        return false;
    Camera c = m_scene.camera();
    c.orbit(c.azimuth(), c.elevation(), c.distance() * std::pow(0.9, steps));
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (now - m_wheelAt > 600)
        ++m_wheel;
    m_wheelAt = now;
    setCamera(c, tr("Move the View"), QStringLiteral("space-wheel-%1").arg(m_wheel));
    return true;
}

bool SpaceTool::wantsKey(const QKeyEvent *e) const
{
    const int k = e->key();
    if (m_gesture.drag != Drag::None)
        return k == Qt::Key_Escape || (k >= Qt::Key_0 && k <= Qt::Key_9) || k == Qt::Key_Period
            || k == Qt::Key_Minus || k == Qt::Key_Backspace || k == Qt::Key_Comma;
    if (e->modifiers() & ~(Qt::KeypadModifier))
        return false;
    if (m_matching && k == Qt::Key_Escape)
        return true;
    return k == Qt::Key_F || k == Qt::Key_1 || k == Qt::Key_3 || k == Qt::Key_7
        || (k == Qt::Key_Escape && (m_object || !m_bone.isEmpty()));
}

bool SpaceTool::keyPress(QKeyEvent *e)
{
    const int k = e->key();
    if (m_gesture.drag != Drag::None) {
        if (k == Qt::Key_Escape) {
            cancel();
            return true;
        }
        if ((k >= Qt::Key_0 && k <= Qt::Key_9) || k == Qt::Key_Period || k == Qt::Key_Comma)
            m_typed += k == Qt::Key_Comma ? QStringLiteral(".") : e->text();
        else if (k == Qt::Key_Minus)
            m_typed = m_typed.startsWith(QLatin1Char('-')) ? m_typed.mid(1) : QLatin1Char('-') + m_typed;
        else if (k == Qt::Key_Backspace)
            m_typed.chop(1);
        else
            return false;
        ToolEvent at;
        at.viewPos = m_gesture.at;
        at.modifiers = e->modifiers();
        m_gesture.moved = true;
        apply(at);
        return true;
    }
    if (k == Qt::Key_Escape && m_matching) {
        m_matching = false;
        m_matchLines.clear();
        requestRepaint();
    } else if (k == Qt::Key_F)
        frameChosen();
    else if (k == Qt::Key_1)
        lookFrom(0, 0);
    else if (k == Qt::Key_3)
        lookFrom(90, 0);
    else if (k == Qt::Key_7)
        lookFrom(0, 89.9);
    else if (k == Qt::Key_Escape) {
        if (!m_bone.isEmpty())
            choose(m_object);
        else
            choose(0);
    } else
        return false;
    return true;
}

bool SpaceTool::handleEditAction(EditAction action)
{
    if (action != EditAction::Delete)
        return false;
    refresh();
    // While parts are chosen, they are what goes.
    if (m_mode == Mode::Shape && shapedObject() && chosenParts()) {
        select(QStringLiteral("del"));
        return true;
    }
    if (!m_object || !m_scene.space())
        return false;
    const int gone = m_object;
    m_object = 0;
    m_bone.clear();
    QString error;
    if (!edit(*document(), m_layer, QStringLiteral("obj - %1").arg(gone), tr("Delete Object"), &error))
        showMessage(error);
    return true;
}

// --- Drawing over the canvas ----------------------------------------------------

QRectF SpaceTool::cubeRect() const
{
    const double side = kit::px(74);
    return QRectF(canvas()->width() - side - kit::px(14), kit::px(14), side, side);
}

// The faces of the cube: front, back, right, left, top, bottom.
struct SpaceTool::Cube {
    struct Face {
        int number;
        QPolygonF shape;
        double towards; // How much it faces the eye
    };
    static QVector<Face> faces(const Camera &c, const QRectF &box)
    {
        static const double normals[6][3] = { { 0, 0, 1 }, { 0, 0, -1 }, { 1, 0, 0 }, { -1, 0, 0 }, { 0, 1, 0 }, { 0, -1, 0 } };
        const Vec right = c.right(), up = c.up(), back = c.forward() * -1.0;
        const double half = box.width() * 0.3;
        QVector<Face> out;
        for (int i = 0; i < 6; ++i) {
            const Vec n { normals[i][0], normals[i][1], normals[i][2] };
            const double towards = dot(n, back);
            if (towards <= 0.01)
                continue;
            const Vec a = i >= 4 ? Vec { 1, 0, 0 } : cross({ 0, 1, 0 }, n);
            const Vec b = cross(n, a);
            QPolygonF shape;
            for (const auto &[u, v] : { std::pair(-1, -1), std::pair(1, -1), std::pair(1, 1), std::pair(-1, 1) }) {
                const Vec p = n + a * u + b * v;
                shape << box.center() + QPointF(dot(p, right), -dot(p, up)) * half;
            }
            out.push_back({ i, shape, towards });
        }
        return out;
    }
};

int SpaceTool::cubeFace(const QPointF &at) const
{
    if (!m_scene.space() || m_scene.items().isEmpty() || !cubeRect().contains(at))
        return -1;
    for (const auto &face : Cube::faces(m_scene.camera(), cubeRect()))
        if (face.shape.containsPoint(at, Qt::OddEvenFill))
            return face.number;
    return -1;
}

void SpaceTool::paintCube(QPainter &p)
{
    const QRectF box = cubeRect();
    const auto &c = Theme::colors();
    p.setPen(Qt::NoPen);
    QColor back = c.panel;
    back.setAlpha(190);
    p.setBrush(back);
    p.drawEllipse(box);
    const QString labels[6] = { tr("Front"), tr("Back"), tr("Right"), tr("Left"), tr("Top"), tr("Under") };
    QFont f = p.font();
    f.setPixelSize(kit::px(10));
    p.setFont(f);
    for (const auto &face : Cube::faces(m_scene.camera(), box)) {
        QColor fill = c.panelAlt;
        fill = face.number == m_hoverFace ? c.accent : fill.lighter(c.dark ? 100 + int(face.towards * 45) : 92 + int(face.towards * 10));
        p.setBrush(fill);
        p.setPen(QPen(c.textDim, 1));
        p.drawPolygon(face.shape);
        if (face.towards > 0.45) {
            p.setPen(face.number == m_hoverFace ? c.accentText : c.text);
            p.drawText(face.shape.boundingRect(), Qt::AlignCenter, labels[face.number]);
        }
    }
}

// Nothing in 3D yet. A 3D layer that is only hidden (after "turn into
// drawing") does not count: the card would cover the new drawing.
bool SpaceTool::offersNew() const
{
    if (!m_scene.space())
        return !viewLayer(*document());
    return m_scene.items().isEmpty();
}

QVector<QPair<QString, QRectF>> SpaceTool::emptyButtons() const
{
    const double w = kit::px(132), h = kit::px(96), gap = kit::px(12);
    const QPointF middle = QRectF(canvas()->rect()).center();
    QVector<QPair<QString, QRectF>> out;
    double x = middle.x() - (3 * w + 2 * gap) / 2;
    for (const char *kind : { "mannequin", "cube", "file" }) {
        out.push_back({ QString::fromLatin1(kind), QRectF(x, middle.y() - h / 2, w, h) });
        x += w + gap;
    }
    return out;
}

void SpaceTool::paintBox(QPainter &p, const Item &item, const QColor &colour)
{
    if (!item.boxed)
        return;
    std::optional<QPointF> corner[8];
    for (int i = 0; i < 8; ++i)
        corner[i] = m_scene.project({ i & 1 ? item.high[0] : item.low[0], i & 2 ? item.high[1] : item.low[1],
            i & 4 ? item.high[2] : item.low[2] });
    p.setPen(QPen(colour, 1.2, Qt::DashLine));
    for (int i = 0; i < 8; ++i)
        for (int bit = 1; bit < 8; bit <<= 1)
            if (!(i & bit) && corner[i] && corner[i | bit])
                p.drawLine(*corner[i], *corner[i | bit]);
}

void SpaceTool::paintGrid(QPainter &p)
{
    // Only under what stands there: the picture is cut out of the lines.
    const Layer *l = document()->scene().findLayer(m_layer);
    if (!l)
        return;
    const QSize size = canvas()->size();
    const double dpr = canvas()->devicePixelRatioF();
    QImage lines(size * dpr, QImage::Format_ARGB32_Premultiplied);
    lines.setDevicePixelRatio(dpr);
    lines.fill(Qt::transparent);
    QPainter q(&lines);
    q.setRenderHint(QPainter::Antialiasing);
    const QTransform toView = pictureToView();
    const QSize f = frameSize();
    QPainterPath frame;
    frame.addPolygon(toView.map(QPolygonF(QRectF(0, 0, f.width(), f.height()))));
    q.setClipPath(frame);
    const Vec forward = m_scene.camera().forward();
    const Vec eye = m_scene.camera().eye;
    const auto line = [&](Vec a, Vec b, const QColor &c) {
        // Cut off what lies behind the eye.
        double da = dot(a - eye, forward) - 0.1, db = dot(b - eye, forward) - 0.1;
        if (da <= 0 && db <= 0)
            return;
        if (da < 0)
            a = a + (b - a) * (da / (da - db));
        else if (db < 0)
            b = b + (a - b) * (db / (db - da));
        const auto u = m_scene.project(a), v = m_scene.project(b);
        if (u && v) {
            q.setPen(QPen(c, 1));
            q.drawLine(*u, *v);
        }
    };
    const QColor faint(128, 132, 140, 90), strong(128, 132, 140, 160);
    for (int i = -10; i <= 10; ++i) {
        const double v = i * 0.5;
        line({ v, 0, -5 }, { v, 0, 5 }, i == 0 ? QColor(kAxis[2].red(), kAxis[2].green(), kAxis[2].blue(), 170) : i % 2 ? faint : strong);
        line({ -5, 0, v }, { 5, 0, v }, i == 0 ? QColor(kAxis[0].red(), kAxis[0].green(), kAxis[0].blue(), 170) : i % 2 ? faint : strong);
    }
    // The figure stands in front of the floor.
    const QImage *cover = nullptr;
    QImage full;
    if (m_free)
        cover = &m_freeImage;
    else if (m_gesture.working && !m_lastDraft.isNull())
        cover = &m_lastDraft;
    else if (m_posed) {
        const double scale = pictureScale();
        WpSpaceView view = frameView({ std::max(1, qRound(f.width() * scale)), std::max(1, qRound(f.height() * scale)) });
        view.line_scale = scale;
        // The same picture the layer is drawn from, so it is not made twice.
        full = m_standRevision ? m_lastDraft : renderSpace3D(*l->generator.space, view, space3dValues(l->generator, document()->currentFrame()));
        cover = &full;
    }
    if (cover && !cover->isNull()) {
        q.setCompositionMode(QPainter::CompositionMode_DestinationOut);
        q.setClipping(false);
        q.setRenderHint(QPainter::SmoothPixmapTransform);
        q.setTransform(toView);
        q.drawImage(QRectF(0, 0, f.width(), f.height()), *cover);
    }
    q.end();
    p.drawImage(0, 0, lines);
}

void SpaceTool::paintJoints(QPainter &p)
{
    const auto &c = Theme::colors();
    const double r = 6.5 * kit::scale();
    const bool dragging = m_gesture.drag == Drag::Joint;
    for (const Joint &j : m_scene.joints()) {
        const auto at = m_scene.project(j.at);
        if (!at)
            continue;
        const bool chosen = j.object == m_object && j.name == m_bone;
        const bool hot = j.object == m_hoverObject && j.name == m_hoverBone;
        const bool main = j.human.endsWith(QLatin1String("Hand")) || j.human.endsWith(QLatin1String("Foot"))
            || j.human == QLatin1String("hips") || j.human == QLatin1String("head");
        if (dragging && !chosen)
            p.setOpacity(0.35);
        p.setPen(QPen(QColor(20, 24, 32, 210), 1.4));
        p.setBrush(chosen ? c.accent : hot ? c.accent.lighter(150) : QColor(255, 255, 255, main ? 235 : 170));
        const double size = chosen || hot ? r * 1.2 : main ? r : r * 0.72;
        p.drawEllipse(*at, size, size);
        p.setOpacity(1);
        if (chosen && !dragging) {
            p.setBrush(Qt::NoBrush);
            const double ring = kTwistRing * kit::scale();
            p.setPen(QPen(QColor(20, 24, 32, 120), 4));
            p.drawEllipse(*at, ring, ring);
            p.setPen(QPen(c.accent, 2));
            p.drawEllipse(*at, ring, ring);
        }
    }
}

void SpaceTool::paintGizmo(QPainter &p)
{
    const Item *item = m_scene.item(m_object);
    if (!item || m_mode == Mode::Pose || m_mode == Mode::Shape)
        return;
    paintBox(p, *item, Theme::colors().accent);
    const Vec origin = pivotOf(*item);
    const auto centre = m_scene.project(origin);
    if (!centre)
        return;
    const double length = gizmoLength(origin);
    const Handle hot = m_gesture.drag == Drag::Gizmo ? m_gesture.handle : m_hoverHandle;
    const Handle handles[3] = { Handle::X, Handle::Y, Handle::Z };
    for (int i = 0; i < 3; ++i) {
        const Vec axis = handleAxis(handles[i], *item);
        const QColor colour = hot == handles[i] ? kAxis[i].lighter(140) : kAxis[i];
        const double width = hot == handles[i] ? 5 : 3.2;
        if (m_mode == Mode::Turn) {
            const Vec u = normalised(cross(axis, std::abs(axis[1]) < 0.9 ? Vec { 0, 1, 0 } : Vec { 1, 0, 0 }));
            const Vec v = cross(axis, u);
            const Vec towards = normalised(m_scene.camera().eye - origin);
            std::optional<QPointF> last;
            for (int k = 0; k <= 64; ++k) {
                const double a = k * 2 * kPi / 64;
                const Vec d = u * std::cos(a) + v * std::sin(a);
                const auto q = m_scene.project(origin + d * (length * 0.8));
                if (q && last) {
                    QColor c = colour;
                    c.setAlpha(dot(d, towards) < -0.05 ? 90 : 255);
                    p.setPen(QPen(c, width, Qt::SolidLine, Qt::RoundCap));
                    p.drawLine(*last, *q);
                }
                last = q;
            }
            continue;
        }
        const auto end = m_scene.project(origin + axis * length);
        if (!end)
            continue;
        const QPointF dir = *end - *centre;
        const double l = std::hypot(dir.x(), dir.y());
        if (l < 6)
            continue;
        const QPointF u = dir / l, n(-u.y(), u.x());
        p.setPen(QPen(QColor(20, 24, 32, 110), width + 2, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(*centre + u * 9, *end);
        p.setPen(QPen(colour, width, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(*centre + u * 9, *end);
        p.setPen(QPen(QColor(20, 24, 32, 160), 1));
        p.setBrush(colour);
        if (m_mode == Mode::Move)
            p.drawPolygon(QPolygonF { *end + u * 16, *end + n * 8, *end - n * 8 });
        else
            p.drawRect(QRectF(*end - QPointF(7, 7), QSizeF(14, 14)));
    }
    p.setPen(QPen(QColor(20, 24, 32, 200), 1.4));
    p.setBrush(Qt::NoBrush);
    if (m_mode == Mode::Turn) {
        const double ring = kGizmo * kit::scale();
        p.setPen(QPen(hot == Handle::Free ? QColor(255, 255, 255) : QColor(170, 175, 185, 200), hot == Handle::Free ? 4 : 2));
        p.drawEllipse(*centre, ring, ring);
    } else {
        p.setBrush(hot == Handle::Free ? Theme::colors().accent : QColor(255, 255, 255, 220));
        p.drawEllipse(*centre, 8 * kit::scale(), 8 * kit::scale());
    }
}

void SpaceTool::paintOverlay(QPainter &p, const CanvasView &)
{
    refresh();
    p.setRenderHint(QPainter::Antialiasing);
    const auto &c = Theme::colors();
    if (offersNew()) {
        const auto buttons = emptyButtons();
        QRectF all = buttons.first().second.united(buttons.last().second).adjusted(-16, -44, 16, 16);
        p.setPen(Qt::NoPen);
        p.setBrush(c.panel);
        p.drawRoundedRect(all, 12, 12);
        p.setPen(c.text);
        p.drawText(QRectF(all.left(), all.top() + 6, all.width(), 30), Qt::AlignCenter, tr("Put something in"));
        const QString names[3] = { tr("Mannequin"), tr("Cube"), tr("Model file...") };
        const char *const icons[3] = { "space/figure", "space/cube", "space/file" };
        for (int i = 0; i < 3; ++i) {
            const QRectF box = buttons[i].second;
            p.setPen(Qt::NoPen);
            p.setBrush(kit::track());
            p.drawRoundedRect(box, 10, 10);
            const int s = kit::px(36);
            icon(QLatin1String(icons[i])).paint(&p, QRect(int(box.center().x()) - s / 2, int(box.top()) + kit::px(14), s, s));
            p.setPen(c.text);
            p.drawText(box.adjusted(0, 0, 0, -kit::px(8)), Qt::AlignHCenter | Qt::AlignBottom, names[i]);
        }
        return;
    }
    const QSize f = frameSize();
    const QPolygonF frame = pictureToView().map(QPolygonF(QRectF(0, 0, f.width(), f.height())));
    if (m_free) {
        p.setPen(Qt::NoPen);
        p.setBrush(c.pasteboard.lighter(c.dark ? 140 : 104));
        p.drawPolygon(frame);
        if (!m_freeImage.isNull()) {
            p.save();
            p.setRenderHint(QPainter::SmoothPixmapTransform);
            p.setTransform(pictureToView(), true);
            p.drawImage(QRectF(0, 0, f.width(), f.height()), m_freeImage);
            p.restore();
        }
        p.setPen(QPen(c.warning, 2, Qt::DashLine));
        p.setBrush(Qt::NoBrush);
        p.drawPolygon(frame);
    }
    if (m_grid)
        paintGrid(p);
    if (m_mode == Mode::Shape) {
        paintShape(p);
    } else if (m_mode == Mode::Pose) {
        if (const Item *item = m_scene.item(m_object); item && !item->figure)
            paintBox(p, *item, c.accent);
        paintJoints(p);
    } else {
        paintGizmo(p);
    }
    if (m_matching) {
        QVector<QLineF> shown;
        for (const QLineF &q : std::as_const(m_matchLines))
            shown << QLineF(canvas()->stageToView().map(q.p1()), canvas()->stageToView().map(q.p2()));
        if (m_gesture.drag == Drag::Match)
            shown << QLineF(m_gesture.press, m_gesture.at);
        for (int i = 0; i < shown.size(); ++i) {
            p.setPen(QPen(QColor(20, 24, 32, 180), 4, Qt::SolidLine, Qt::RoundCap));
            p.drawLine(shown[i]);
            p.setPen(QPen(kAxis[i < 2 ? 0 : 2], 2.2, Qt::SolidLine, Qt::RoundCap));
            p.drawLine(shown[i]);
        }
    }
    paintCube(p);
    if (!m_readout.isEmpty()) {
        const QString text = m_typed.isEmpty() ? m_readout : m_readout + QStringLiteral("  [") + m_typed + QLatin1Char(']');
        const QFontMetricsF fm(p.font());
        QRectF box(0, 0, fm.horizontalAdvance(text) + 18, fm.height() + 8);
        box.moveTopLeft(m_gesture.at + QPointF(22, 22));
        box.moveRight(std::min(box.right(), double(canvas()->width() - 4)));
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(20, 24, 32, 215));
        p.drawRoundedRect(box, box.height() / 2, box.height() / 2);
        p.setPen(Qt::white);
        p.drawText(box, Qt::AlignCenter, text);
    }
}

void SpaceTool::saveSettings(QSettings &settings) const
{
    settings.setValue(QStringLiteral("drag"), int(m_mode));
    settings.setValue(QStringLiteral("grid"), m_grid);
    settings.setValue(QStringLiteral("snap"), m_snap);
    settings.setValue(QStringLiteral("axes"), int(m_axes));
    settings.setValue(QStringLiteral("pivot"), int(m_pivot));
    settings.setValue(QStringLiteral("parts"), int(m_element));
    settings.setValue(QStringLiteral("box"), m_box);
    settings.setValue(QStringLiteral("brush"), int(m_brush));
    settings.setValue(QStringLiteral("brushSize"), m_radius);
    settings.setValue(QStringLiteral("brushStrength"), m_strength);
    settings.setValue(QStringLiteral("mirror"), m_mirror);
}

void SpaceTool::loadSettings(QSettings &settings)
{
    const auto choice = [&](const char *key, int now, int most) {
        return std::clamp(settings.value(QLatin1String(key), now).toInt(), 0, most);
    };
    m_mode = Mode(choice("drag", int(m_mode), int(Mode::Shape)));
    m_grid = settings.value(QStringLiteral("grid"), m_grid).toBool();
    m_snap = settings.value(QStringLiteral("snap"), m_snap).toBool();
    m_axes = Space(choice("axes", int(m_axes), 1));
    m_pivot = Pivot(choice("pivot", int(m_pivot), 2));
    m_element = Element(choice("parts", int(m_element), 2));
    m_box = settings.value(QStringLiteral("box"), m_box).toBool();
    m_brush = Brush(choice("brush", int(m_brush), int(Brush::Flatten)));
    m_radius = std::clamp(settings.value(QStringLiteral("brushSize"), m_radius).toDouble(), 0.001, 100.0);
    m_strength = std::clamp(settings.value(QStringLiteral("brushStrength"), m_strength).toDouble(), 0.0, 1.0);
    m_mirror = settings.value(QStringLiteral("mirror"), m_mirror).toBool();
    emit optionsChanged();
    requestRepaint();
}

QWidget *SpaceTool::createOptionsWidget(QWidget *parent)
{
    auto *form = new OptionsForm(parent);
    form->addButtonRow(tr("Drag"), { tr("Pose"), tr("Move"), tr("Turn"), tr("Size"), tr("Shape") }, int(m_mode),
        [this](int i) { setMode(Mode(i)); });
    form->addCheck(tr("Snap to steps"), m_snap, [this](bool on) { setSnap(on); }, tr("Hold Ctrl for the same"));
    form->addCheck(tr("Floor grid"), m_grid, [this](bool on) { setGrid(on); });
    form->addButtonRow(tr("Axes"), { tr("World"), tr("Object") }, int(m_axes),
        [this](int i) { setAxes(Space(i)); });
    form->addCombo(tr("Turn about"), { tr("The object's point"), tr("Its middle"), tr("The middle of the floor") },
        int(m_pivot), [this](int i) { setPivot(Pivot(i)); });
    return form;
}

} // namespace wp::space

namespace wp {
using space::SpaceTool;
WP_REGISTER_TOOL(SpaceTool)
} // namespace wp
