#include "app/space/SpaceMatch.h"

#include "app/space/SpaceDoc.h"
#include "core/Document.h"
#include "core/Scene.h"

#include <QCoreApplication>

#include <algorithm>
#include <cmath>
#include <optional>

namespace wp::space {

namespace {

    constexpr double kPi = 3.14159265358979323846;

    QString say(const char *text) { return QCoreApplication::translate("wp::Space", text); }

    // Where two lines meet, measured from the middle of the picture with y up.
    std::optional<QPointF> meet(const QLineF &a, const QLineF &b)
    {
        const double cross = a.dx() * b.dy() - a.dy() * b.dx();
        if (std::abs(cross) < 0.004 * a.length() * b.length()) // As good as parallel
            return std::nullopt;
        const QPointF d = b.p1() - a.p1();
        const double t = (d.x() * b.dy() - d.y() * b.dx()) / cross;
        return a.pointAt(t);
    }

} // namespace

bool matchCamera(Document &doc, Uid layer, const QVector<QLineF> &lines, QString *error)
{
    const auto fail = [&](const QString &why) {
        if (error)
            *error = why;
        return false;
    };
    const Layer *l = doc.scene().findLayer(layer);
    if (!isSpaceLayer(l))
        return fail(say("There is no 3D layer to match."));
    if (lines.size() < 4 || std::any_of(lines.cbegin(), lines.cend(), [](const QLineF &q) { return q.length() < 10; }))
        return fail(say("Draw two longer lines along each of the two directions."));
    const QSize frame(doc.scene().width, doc.scene().height);
    const QTransform toPicture = pictureToStage(doc, *l, doc.currentFrame()).inverted();
    const auto own = [&](const QPointF &stage) {
        const QPointF p = toPicture.map(stage);
        return QPointF(p.x() - frame.width() / 2.0, frame.height() / 2.0 - p.y());
    };
    QVector<QLineF> in;
    for (const QLineF &q : lines)
        in << QLineF(own(q.p1()), own(q.p2()));
    const auto first = meet(in[0], in[1]), second = meet(in[2], in[3]);
    if (!first || !second)
        return fail(say("Two of the lines are parallel. Draw lines that run towards a vanishing point."));
    // Two directions at right angles: their vanishing points give the lens.
    const double squared = -QPointF::dotProduct(*first, *second);
    if (squared < 1)
        return fail(say("No camera sees these lines at right angles. Check which lines belong together."));
    const double f = std::sqrt(squared);
    // Each direction in the camera's terms: right, up, ahead.
    Vec x = normalised({ first->x(), first->y(), f });
    Vec z = normalised({ second->x(), second->y(), f });
    if (x[0] < 0)
        x = x * -1.0; // x runs to the right
    if (z[2] > 0)
        z = z * -1.0; // z comes towards the eye
    Vec y = normalised(cross(z, x));
    // Right-handed on the screen, which looks along "ahead".
    y = y * -1.0;
    if (y[1] < 0) { // Up is up
        x = x * -1.0;
        y = y * -1.0;
    }
    // The camera's own axes in the world.
    const Vec right { x[0], y[0], z[0] }, up { x[1], y[1], z[1] }, ahead { x[2], y[2], z[2] };
    if (std::abs(ahead[1]) > 0.999)
        return fail(say("Straight from above the lens cannot be told."));

    const auto posedScene = posed(*l, doc.currentFrame());
    const QJsonObject camera = outline(*posedScene).value(QLatin1String("camera")).toObject();
    const double distance = std::max(0.5, length(vecOf(camera.value(QLatin1String("eye"))) - vecOf(camera.value(QLatin1String("target")))));
    // The floor's middle stays at the same place of the picture.
    const WpSpaceView view = frameView(frame);
    const double origin[3] = { 0, 0, 0 };
    double seen[3];
    double u = 0, v = -0.25 * frame.height();
    if (wp_space_project(posedScene->handle(), &view, "", origin, seen) && seen[0] >= 0 && seen[0] <= frame.width()
        && seen[1] >= 0 && seen[1] <= frame.height()) {
        u = seen[0] - frame.width() / 2.0;
        v = frame.height() / 2.0 - seen[1];
    }
    const Vec towards = normalised(ahead * f + right * u + up * v);
    const Vec eye = towards * -distance;
    const Vec target = eye + ahead * distance;
    // How far the camera leans from level.
    Vec level = cross(ahead, { 0, 1, 0 });
    level = normalised(level);
    const Vec levelUp = cross(level, ahead);
    const double roll = std::atan2(dot(up, level), dot(up, levelUp)) * 180 / kPi;
    const double lens = f * 24.0 / frame.height();
    const auto script = [&](double r) {
        return QStringLiteral("cam eye=%1 target=%2 lens=%3 roll=%4 ortho=0 upright=0 shift=0,0")
            .arg(commas(eye), commas(target))
            .arg(lens)
            .arg(r);
    };
    // Which way the engine counts the lean is tried out: the point up the
    // scene must land where it should.
    const Vec probe = target + up * (distance * 0.1);
    double best = roll, off = 1e30;
    for (const double r : { roll, -roll }) {
        auto trial = posedScene->edited(script(r));
        if (trial && wp_space_project(trial->handle(), &view, "", probe.data(), seen)) {
            const double miss = std::abs(seen[0] - frame.width() / 2.0);
            if (miss < off)
                off = miss, best = r;
        }
    }
    return edit(doc, layer, script(best), say("Match Camera"), error);
}

} // namespace wp::space
