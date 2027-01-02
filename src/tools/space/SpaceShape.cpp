// Shaping an object on the canvas: choosing points, edges and faces, moving
// them, cutting along a drawn line, and brushes. The steps themselves are in
// the engine; the panel offers them.

#include "tools/space/SpaceTool.h"

#include "app/Theme.h"
#include "canvas/CanvasView.h"
#include "core/Document.h"
#include "widgets/kit/Kit.h"

#include <QJsonArray>
#include <QSet>
#include <QPainter>
#include <QPainterPath>

#include <algorithm>
#include <cmath>

namespace wp::space {

namespace {
    constexpr double kPi = 3.14159265358979323846;
}

int SpaceTool::shapedObject()
{
    refresh();
    const Item *item = m_scene.item(m_object);
    if (!item || item->figure || !item->mesh || !item->visible || item->locked)
        return 0;
    return item->id;
}

QString SpaceTool::onObject(const QString &operation)
{
    const Item *item = m_scene.item(m_object);
    if (!item)
        return {};
    // The engine keeps the choice with the scene; a new object starts one.
    if (m_posed && currentObject(*m_posed) == item->id)
        return operation;
    const QString mode = m_element == Element::Points ? QStringLiteral("v")
        : m_element == Element::Edges                 ? QStringLiteral("e")
                                                      : QStringLiteral("f");
    return QStringLiteral("sel obj %1\nsel mode %2\n%3").arg(item->id).arg(mode, operation);
}

bool SpaceTool::select(const QString &operation)
{
    if (!shapedObject())
        return false;
    QString error;
    const bool choosing = operation.startsWith(QLatin1String("sel "));
    const bool done = edit(*document(), m_layer, onObject(operation),
        choosing ? tr("Select") : tr("Shape"), &error,
        choosing ? QStringLiteral("space-select") : QString());
    if (!done)
        showMessage(error.section(QStringLiteral(": "), -1), 4000);
    refresh();
    requestRepaint();
    emit sceneShownChanged();
    return done;
}

int SpaceTool::chosenParts()
{
    if (!shapedObject() || !m_posed)
        return 0;
    const QJsonObject s = m_posed->query(QStringLiteral("selection"));
    if (s.value(QLatin1String("obj")).toInt() != m_object)
        return 0;
    return int(std::max(s.value(QLatin1String("items")).toArray().size(), s.value(QLatin1String("edges")).toArray().size()));
}

void SpaceTool::setElement(Element element)
{
    m_element = element;
    if (shapedObject() && currentObject(*m_posed) == m_object)
        select(QStringLiteral("sel mode %1").arg(element == Element::Points ? "v" : element == Element::Edges ? "e" : "f"));
    emit optionsChanged();
    emit sceneShownChanged();
    requestRepaint();
}

void SpaceTool::setBrush(Brush brush)
{
    m_brush = brush;
    m_knife = false;
    emit optionsChanged();
    requestRepaint();
}

void SpaceTool::setBoxSelects(bool on)
{
    m_box = on;
    emit optionsChanged();
}

void SpaceTool::startKnife()
{
    m_knife = true;
    m_brush = Brush::None;
    emit optionsChanged();
    showMessage(tr("Draw a line across the object to cut it."), 4000);
}

bool SpaceTool::run(const Step &step)
{
    commitPreview();
    if (!shapedObject() || !m_posed)
        return false;
    QVector<double> values;
    for (const auto &a : step.amounts)
        values << a.value;
    const auto base = m_posed;
    const QString script = onObject(step.script(values));
    QString error;
    auto next = base->edited(script, &error);
    if (!next) {
        showMessage(error.section(QStringLiteral(": "), -1), 5000);
        return false;
    }
    m_stepKey = QStringLiteral("space-step-%1").arg(++m_serial);
    m_step = step;
    m_stepBase = base;
    m_stepResult = next->revision();
    commit(*document(), m_layer, std::move(next), step.name, m_stepKey);
    refresh();
    requestRepaint();
    emit sceneShownChanged();
    return true;
}

const SpaceTool::Step *SpaceTool::lastStep() const
{
    const Layer *l = document() ? document()->scene().findLayer(m_layer) : nullptr;
    // Only while the scene is still as the step left it.
    return m_step && isSpaceLayer(l) && l->generator.space->revision() == m_stepResult ? &*m_step : nullptr;
}

void SpaceTool::adjust(int amount, double value)
{
    if (!m_step || amount < 0 || amount >= m_step->amounts.size() || !canvas())
        return;
    if (m_gesture.drag != Drag::Panel) {
        if (!lastStep())
            return;
        beginGesture(Drag::Panel, {});
        if (m_gesture.drag != Drag::Panel)
            return;
        // From the scene before the step: the step is done again.
        m_gesture.base = m_stepBase;
        m_gesture.label = m_step->name;
        m_gesture.mergeKey = m_stepKey;
    }
    m_step->amounts[amount].value = value;
    QVector<double> values;
    for (const auto &a : std::as_const(m_step->amounts))
        values << a.value;
    // The choice the step started from is in the base.
    const Item *item = m_scene.item(m_object);
    const QString script = m_step->script(values);
    const bool current = item && currentObject(*m_stepBase) == item->id;
    m_gesture.moved = true;
    show(current ? script : QStringLiteral("sel obj %1\n%2").arg(m_object).arg(script));
}

void SpaceTool::adjusted()
{
    commitPreview();
    emit sceneShownChanged();
}

std::shared_ptr<const Scene3D> SpaceTool::cage()
{
    const auto now = m_scene.shared();
    if (!now || !m_object)
        return nullptr;
    if (m_cage && m_cageOf == now->revision() && m_cageObject == m_object)
        return m_cage;
    const int mods = int(object(*now, m_object).value(QLatin1String("modifiers")).toArray().size());
    m_cageOf = now->revision();
    m_cageObject = m_object;
    m_cage = now;
    if (mods) {
        auto copy = now->clone();
        if (currentObject(*copy) != m_object)
            copy->apply(QStringLiteral("sel obj %1").arg(m_object));
        for (int i = 0; i < mods; ++i)
            copy->apply(QStringLiteral("mod - 0"));
        m_cage = copy;
    }
    return m_cage;
}

bool SpaceTool::pressShape(const ToolEvent &e)
{
    const int id = shapedObject();
    const QPointF at = e.viewPos;
    if (m_knife && id) {
        beginGesture(Drag::Knife, at);
        return true;
    }
    if (m_brush != Brush::None && id) {
        SceneView view;
        view.set(cage(), frameSize(), pictureToView(), m_free);
        WpHit hit {};
        if (view.pick(at, hit) && int(hit.object) == id) {
            beginGesture(Drag::Sculpt, at);
            m_gesture.object = id;
            m_gesture.anchor = { hit.point[0], hit.point[1], hit.point[2] };
            m_gesture.moved = true;
            if (m_brush != Brush::Grab)
                dab(e);
            return true;
        }
        beginGesture(Drag::Orbit, at);
        return true;
    }
    if (m_box || e.modifiers & Qt::ControlModifier) {
        beginGesture(Drag::Box, at);
        return true;
    }
    if (e.modifiers & Qt::ShiftModifier) {
        // Adding to the choice, or taking away by clicking it again.
        WpHit hit {};
        SceneView view;
        view.set(cage(), frameSize(), pictureToView(), m_free);
        if (!id || !view.pick(at, hit) || int(hit.object) != id)
            return false;
    }
    SceneView view;
    view.set(cage(), frameSize(), pictureToView(), m_free);
    WpHit hit {};
    const bool hitIt = m_scene.space() && view.pick(at, hit);
    if (!hitIt) {
        beginGesture(Drag::Orbit, at);
        return true;
    }
    if (int(hit.object) != id) {
        // Another object: it is the one to shape now.
        choose(int(hit.object));
        if (!shapedObject()) {
            showMessage(tr("A figure is posed, not shaped. Choose another object."), 3000);
            return true;
        }
        return true;
    }
    const bool add = e.modifiers & Qt::ShiftModifier;
    const QString more = add ? QStringLiteral(" add=1") : QString();
    // Is it chosen already? Then the drag moves what is chosen.
    const QJsonObject chosen = m_posed->query(QStringLiteral("selection"));
    bool already = false;
    if (chosen.value(QLatin1String("obj")).toInt() == id) {
        const QJsonArray items = chosen.value(QLatin1String("items")).toArray();
        if (m_element == Element::Faces)
            already = items.contains(int(hit.face));
        else if (m_element == Element::Points)
            already = items.contains(int(hit.vertex));
        else
            for (const QJsonValue &pair : chosen.value(QLatin1String("edges")).toArray()) {
                const int a = pair.toArray().at(0).toInt(), b = pair.toArray().at(1).toInt();
                already = already || (std::min(a, b) == int(std::min(hit.edge_a, hit.edge_b)) && std::max(a, b) == int(std::max(hit.edge_a, hit.edge_b)));
            }
    }
    if (!already) {
        if (m_element == Element::Faces)
            select(QStringLiteral("sel f %1%2").arg(hit.face).arg(more));
        else if (m_element == Element::Points)
            select(QStringLiteral("sel v %1%2").arg(hit.vertex).arg(more));
        else
            select(QStringLiteral("sel e %1:%2%3").arg(hit.edge_a).arg(hit.edge_b).arg(more));
    }
    beginGesture(Drag::Parts, at);
    m_gesture.object = id;
    m_gesture.anchor = { hit.point[0], hit.point[1], hit.point[2] };
    return true;
}

void SpaceTool::doubleClick(const ToolEvent &e)
{
    if (m_mode != Mode::Shape || m_brush != Brush::None || m_element == Element::Points)
        return;
    const int id = shapedObject();
    SceneView view;
    view.set(cage(), frameSize(), pictureToView(), m_free);
    WpHit hit {};
    if (!id || !view.pick(e.viewPos, hit) || int(hit.object) != id)
        return;
    cancel();
    if (m_element == Element::Edges)
        select(QStringLiteral("sel loop %1:%2").arg(hit.edge_a).arg(hit.edge_b));
    else
        select(QStringLiteral("sel f %1\nsel linked").arg(hit.face));
}

void SpaceTool::dab(const ToolEvent &e)
{
    Gesture &g = m_gesture;
    SceneView before;
    before.set(g.base, frameSize(), pictureToView(), m_free);
    const Frame back = before.world(g.object).inverse();
    static const char *const names[] = { "", "draw", "smooth", "grab", "inflate", "pinch", "flatten" };
    double strength = m_strength * (e.isTablet ? 0.25 + 0.75 * e.pressure : 1.0);
    if (e.modifiers & Qt::ControlModifier)
        strength = -strength;
    QString line = QStringLiteral("sculpt %1 r=%2").arg(QLatin1String(names[int(m_brush)])).arg(m_radius);
    if (m_mirror)
        line += QStringLiteral(" mirror=x");
    std::shared_ptr<const Scene3D> from = g.working ? std::shared_ptr<const Scene3D>(g.working) : g.base;
    if (m_brush == Brush::Grab) {
        // Pulled as one, from where it was taken hold of.
        const auto to = before.onPlane(e.viewPos, g.anchor, g.camera.forward());
        if (!to)
            return;
        from = g.base;
        line += QStringLiteral(" at=%1 s=1 by=%2").arg(commas(back.point(g.anchor)), commas(back.dir(*to - g.anchor)));
    } else {
        SceneView view;
        view.set(from, frameSize(), pictureToView(), m_free);
        WpHit hit {};
        if (!view.pick(e.viewPos, hit) || int(hit.object) != g.object)
            return;
        line += QStringLiteral(" at=%1 s=%2").arg(commas(back.point({ hit.point[0], hit.point[1], hit.point[2] }))).arg(strength);
    }
    const bool current = currentObject(*from) == g.object;
    auto next = from->edited(current ? line : QStringLiteral("sel obj %1\n%2").arg(g.object).arg(line));
    if (!next)
        return;
    g.working = std::move(next);
    g.dab = e.viewPos;
    m_scene.set(g.working, frameSize(), pictureToView(), m_free);
    askPicture(true);
    m_rest.start();
    requestRepaint();
}

bool SpaceTool::applyShape(const ToolEvent &e)
{
    Gesture &g = m_gesture;
    switch (g.drag) {
    case Drag::Box:
    case Drag::Knife:
        requestRepaint();
        return true;
    case Drag::Sculpt: {
        SceneView before;
        before.set(g.base, frameSize(), pictureToView(), m_free);
        const double apart = std::max(3.0, m_radius * before.pixelsPerMetre(g.anchor) * 0.25);
        if (m_brush == Brush::Grab || QLineF(g.dab, e.viewPos).length() >= apart)
            dab(e);
        requestRepaint();
        return true;
    }
    case Drag::Parts: {
        SceneView before;
        before.set(g.base, frameSize(), pictureToView(), m_free);
        const Vec normal = g.camera.forward();
        const auto from = before.onPlane(g.press, g.anchor, normal), to = before.onPlane(g.at, g.anchor, normal);
        if (!from || !to)
            return true;
        Vec d = *to - *from;
        if (m_snap || e.modifiers & Qt::ControlModifier)
            d = { std::round(d[0] * 20) / 20, std::round(d[1] * 20) / 20, std::round(d[2] * 20) / 20 };
        bool typed = false;
        const double far = m_typed.toDouble(&typed);
        if (typed && length(d) > 1e-9)
            d = normalised(d) * far;
        m_readout = tr("%1 m").arg(length(d), 0, 'f', 2);
        const Vec local = before.world(g.object).inverse().dir(d);
        show(QStringLiteral("mv %1").arg(commas(local)));
        return true;
    }
    default:
        return false;
    }
}

bool SpaceTool::releaseShape(const ToolEvent &e)
{
    Gesture &g = m_gesture;
    if (g.drag == Drag::Box) {
        const QRectF box = QRectF(g.press, e.viewPos).normalized();
        const bool moved = g.moved;
        m_gesture = {};
        const int id = shapedObject();
        if (!moved || !id)
            return true;
        const QJsonObject mesh = cage()->query(QStringLiteral("mesh %1").arg(id));
        const QJsonArray points = mesh.value(QLatin1String("points")).toArray();
        const Frame world = m_scene.world(id);
        QVector<bool> inside(points.size());
        for (int i = 0; i < points.size(); ++i) {
            const auto p = m_scene.project(world.point(vecOf(points.at(i))));
            inside[i] = p && box.contains(*p);
        }
        QStringList chosen;
        if (m_element == Element::Points) {
            for (int i = 0; i < inside.size(); ++i)
                if (inside[i])
                    chosen << QString::number(i);
        } else {
            const QJsonArray faces = mesh.value(QLatin1String("faces")).toArray();
            QSet<qint64> seen;
            for (int f = 0; f < faces.size(); ++f) {
                const QJsonArray ring = faces.at(f).toArray();
                bool all = true;
                for (int i = 0; i < ring.size(); ++i) {
                    const int a = ring.at(i).toInt(), b = ring.at((i + 1) % ring.size()).toInt();
                    all = all && inside.value(a);
                    const qint64 key = qint64(std::min(a, b)) << 32 | std::max(a, b);
                    if (m_element == Element::Edges && inside.value(a) && inside.value(b) && !seen.contains(key)) {
                        seen.insert(key);
                        chosen << QStringLiteral("%1:%2").arg(a).arg(b);
                    }
                }
                if (m_element == Element::Faces && all)
                    chosen << QString::number(f);
            }
        }
        const char *word = m_element == Element::Points ? "v" : m_element == Element::Edges ? "e" : "f";
        select(QStringLiteral("sel %1 %2%3").arg(QLatin1String(word),
            chosen.isEmpty() ? QStringLiteral("none") : chosen.join(QLatin1Char(',')),
            e.modifiers & Qt::ShiftModifier ? QStringLiteral(" add=1") : QString()));
        requestRepaint();
        return true;
    }
    if (g.drag == Drag::Knife) {
        const QPointF a = g.press, b = e.viewPos;
        m_gesture = {};
        m_knife = false;
        emit optionsChanged();
        const int id = shapedObject();
        if (!id || QLineF(a, b).length() < 8) {
            requestRepaint();
            return true;
        }
        const Vec towards = m_scene.camera().forward();
        const auto item = m_scene.item(id);
        const Vec middle = item->boxed ? (item->low + item->high) * 0.5 : m_scene.world(id).t;
        const auto p = m_scene.onPlane(a, middle, towards), q = m_scene.onPlane(b, middle, towards);
        if (p && q) {
            const Frame back = m_scene.world(id).inverse();
            select(QStringLiteral("knife %1 %2 toward=%3")
                       .arg(commas(back.point(*p)), commas(back.point(*q)), commas(back.dir(towards))));
        }
        return true;
    }
    // A click on a part without dragging has already chosen it.
    return false;
}

void SpaceTool::paintShape(QPainter &p)
{
    const auto &c = Theme::colors();
    const int id = shapedObject();
    if (id) {
        const auto shown = cage();
        const WpSpaceView view = m_scene.engineView();
        WpLines *lines = shown ? wp_space_overlay(shown->handle(), &view, "", uint32_t(id), nullptr) : nullptr;
        if (lines) {
            const QTransform toView = pictureToView();
            const uint32_t count = wp_lines_count(lines);
            QPainterPath edges, chosenEdges, faces;
            QVector<QPointF> points, chosenPoints;
            for (uint32_t i = 0; i < count; ++i) {
                WpLine line {};
                wp_lines_get(lines, i, &line);
                const auto at = [&](uint32_t k) {
                    return toView.map(QPointF(line.points[2 * k], line.points[2 * k + 1]));
                };
                if (line.kind == WP_LINE_VERTEX)
                    points << at(0);
                else if (line.kind == WP_LINE_VERTEX_CHOSEN)
                    chosenPoints << at(0);
                else if (line.kind == WP_LINE_FACE_CHOSEN && line.count) {
                    QPolygonF ring;
                    for (uint32_t k = 0; k < line.count; ++k)
                        ring << at(k);
                    faces.addPolygon(ring);
                    faces.closeSubpath();
                } else if ((line.kind == WP_LINE_EDGE || line.kind == WP_LINE_EDGE_CHOSEN) && line.count >= 2) {
                    QPainterPath &path = line.kind == WP_LINE_EDGE ? edges : chosenEdges;
                    path.moveTo(at(0));
                    path.lineTo(at(1));
                }
            }
            wp_lines_free(lines);
            QColor veil = c.accent;
            veil.setAlpha(90);
            p.setPen(Qt::NoPen);
            p.setBrush(veil);
            faces.setFillRule(Qt::WindingFill);
            p.drawPath(faces);
            p.setBrush(Qt::NoBrush);
            // A dense mesh is shown more faintly, so that its form stays seen.
            p.setPen(QPen(QColor(40, 120, 190, count > 3000 ? 70 : 170), 1));
            p.drawPath(edges);
            p.setPen(QPen(c.accent, 3, Qt::SolidLine, Qt::RoundCap));
            p.drawPath(chosenEdges);
            p.setPen(QPen(QColor(20, 24, 32, 200), 1));
            p.setBrush(QColor(255, 255, 255, 230));
            for (const QPointF &q : std::as_const(points))
                p.drawEllipse(q, 3, 3);
            p.setBrush(c.accent);
            for (const QPointF &q : std::as_const(chosenPoints))
                p.drawEllipse(q, 5, 5);
        }
    }
    if (m_gesture.drag == Drag::Box && m_gesture.moved) {
        QColor veil = c.accent;
        veil.setAlpha(40);
        p.setPen(QPen(c.accent, 1.2, Qt::DashLine));
        p.setBrush(veil);
        p.drawRect(QRectF(m_gesture.press, m_gesture.at).normalized());
    }
    if (m_gesture.drag == Drag::Knife) {
        p.setPen(QPen(QColor(20, 24, 32), 3));
        p.drawLine(m_gesture.press, m_gesture.at);
        p.setPen(QPen(c.warning, 1.5));
        p.drawLine(m_gesture.press, m_gesture.at);
    }
    if (m_brush != Brush::None && id && !m_gesture.at.isNull()) {
        const Item *item = m_scene.item(id);
        const Vec middle = item->boxed ? (item->low + item->high) * 0.5 : m_scene.world(id).t;
        const double r = m_radius * m_scene.pixelsPerMetre(middle);
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(QColor(255, 255, 255, 200), 2.5));
        p.drawEllipse(m_gesture.at, r, r);
        p.setPen(QPen(QColor(20, 24, 32, 220), 1));
        p.drawEllipse(m_gesture.at, r, r);
    }
}

} // namespace wp::space
