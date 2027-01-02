#include "agent/SpaceOps.h"

#include "app/space/SpaceBeside.h"
#include "app/space/SpaceDoc.h"
#include "app/space/SpaceDraw.h"
#include "app/space/SpaceFromDrawing.h"
#include "app/space/SpaceInsert.h"
#include "app/space/SpaceMatch.h"
#include "app/space/SpacePoses.h"
#include "app/space/SpaceProps.h"
#include "app/space/SpaceWhere.h"
#include "core/Document.h"
#include "core/Scene.h"
#include "tools/Tool.h"
#include "tools/ToolManager.h"

#include <QCoreApplication>
#include <QDir>
#include <QEventLoop>
#include <QFileInfo>
#include <QJsonArray>
#include <QMap>
#include <QRegularExpression>

#include <cmath>

namespace wp::agent {

namespace {

    using space::Vec;

    Reply bad(const QString &why) { return { why, true }; }

    QString n2(double v)
    {
        v = std::round(v * 100) / 100;
        return QString::number(v == 0 ? 0 : v);
    }
    QString three(const Vec &v)
    {
        return n2(v[0]) + QLatin1Char(',') + n2(v[1]) + QLatin1Char(',') + n2(v[2]);
    }

    QStringList words(const QString &line)
    {
        QStringList out;
        QString word;
        bool quoted = false;
        for (const QChar c : line) {
            if (c == QLatin1Char('"')) {
                quoted = !quoted;
            } else if (c.isSpace() && !quoted) {
                if (!word.isEmpty())
                    out << word;
                word.clear();
            } else {
                word += c;
            }
        }
        if (!word.isEmpty())
            out << word;
        return out;
    }

    // An object by name or number; without one, the figure (or the only thing).
    QJsonObject find(const Scene3D &scene, const QString &name, bool figure)
    {
        const QJsonArray all = space::objects(scene);
        for (const QJsonValue &v : all) {
            const QJsonObject o = v.toObject();
            if (!name.isEmpty()) {
                if (o.value("name").toString().compare(name, Qt::CaseInsensitive) == 0
                    || QString::number(o.value("id").toInt()) == name)
                    return o;
            } else if (!figure || space::isFigure(o)) {
                return o;
            }
        }
        return {};
    }

    const char *const kKinds[] = { "mannequin", "hand", "cube", "sphere", "cylinder", "cone", "plane",
        "torus", "capsule", "stairs", "arch" };

    // The file a name stands for in the MCP folder, made if need be; empty
    // with `why`.
    QString exportPath(const QString &file, QString *why)
    {
        const QString folder = filesFolder();
        if (folder.isEmpty()) {
            *why = QStringLiteral("files are off: the user chooses an MCP folder in the settings");
            return {};
        }
        // A name only: nothing is written outside the chosen folder.
        if (file.isEmpty() || file != QFileInfo(file).fileName() || file.startsWith(QLatin1Char('.'))
            || file.contains(QLatin1Char('\\')) || !QDir().mkpath(folder)) {
            *why = QStringLiteral("3d export NAME.glb|obj|stl [selected]");
            return {};
        }
        return QDir(folder).filePath(file);
    }

    Reply run(const AppContext &ctx, Document &doc, const QStringList &w, const QString &rest)
    {
        const QString verb = w.value(0);
        if (verb == "add") {
            QString error;
            for (const space::Prop &p : space::props())
                if (p.id.compare(w.value(1), Qt::CaseInsensitive) == 0) {
                    const int made = space::insertProp(doc, p.id, &error);
                    if (!made)
                        return bad(error);
                    const auto now = space::posed(*doc.layer(space::activeLayer(doc)), doc.currentFrame());
                    return { QStringLiteral("ok \"%1\"").arg(space::object(*now, made).value("name").toString()) };
                }
            const int made = space::insertShape(doc, w.value(1), &error);
            if (!made)
                return bad(w.value(1).isEmpty() ? QStringLiteral("3d add mannequin|hand|cube|sphere|cylinder|cone|plane|torus|capsule|stairs|arch [at X Y Z]") : error);
            const Uid layer = space::activeLayer(doc);
            const auto now = space::posed(*doc.layer(layer), doc.currentFrame());
            const QString name = space::object(*now, made).value("name").toString();
            if (w.value(2) == "at") {
                if (!space::edit(doc, layer, QStringLiteral("xf %1 pos=%2,%3,%4").arg(made).arg(w.value(3).toDouble()).arg(w.value(4).toDouble()).arg(w.value(5).toDouble()),
                        QStringLiteral("3D"), &error))
                    return bad(error);
            }
            return { QStringLiteral("ok \"%1\"").arg(name) };
        }
        if (verb == "text") {
            QString error;
            const double height = w.size() > 2 ? w.value(2).toDouble() : 0.5;
            if (!space::insertText(doc, w.value(1), height > 0 ? height : 0.5, &error))
                return bad(error);
            return { QStringLiteral("ok") };
        }
        // The drawing layer that is current, made solid.
        if (verb == "pull" || verb == "turn") {
            QString error;
            const int made = verb == "pull" ? space::pullDrawing(doc, w.value(1).toDouble(), &error)
                                            : space::turnDrawing(doc, &error);
            if (!made)
                return bad(error);
            const auto now = space::posed(*doc.layer(space::activeLayer(doc)), doc.currentFrame());
            return { QStringLiteral("ok \"%1\"").arg(space::object(*now, made).value("name").toString()) };
        }
        if (verb == "load")
            return bad(QStringLiteral("3d load NAME must be a script of its own"));

        // The camera of a layer hidden by "draw" still gives guides.
        Uid layer = verb == "guides" ? space::viewLayer(doc) : space::activeLayer(doc);
        if (!layer && rest.startsWith("obj +"))
            layer = space::ensureLayer(doc);
        const Layer *l = doc.scene().findLayer(layer);
        if (!space::isSpaceLayer(l))
            return bad(QStringLiteral("there is no 3D layer yet: 3d add mannequin"));
        const auto now = space::posed(*l, doc.currentFrame());
        QString error;
        const auto apply = [&](const QString &script) -> Reply {
            if (script.isEmpty() || !space::edit(doc, layer, script, QStringLiteral("3D"), &error))
                return bad(error.section(QStringLiteral(": "), 1).isEmpty() ? error : error.section(QStringLiteral(": "), 1));
            return { QStringLiteral("ok") };
        };
        if (verb == "pose" && (w.size() == 2 || w.size() == 3)) {
            // 3d pose [FIGURE] sit
            const QJsonObject figure = find(*now, w.size() == 3 ? w[1] : QString(), true);
            const QString wanted = w.last();
            for (const space::Pose &p : space::poses())
                if (p.id.compare(wanted, Qt::CaseInsensitive) == 0 || p.name.compare(wanted, Qt::CaseInsensitive) == 0) {
                    if (!space::isFigure(figure))
                        return bad(QStringLiteral("no figure to pose"));
                    return apply(space::poseScript(*now, figure.value("id").toInt(), p.id));
                }
            if (wanted != "reset" && wanted != "mirror")
                return bad(QStringLiteral("no pose \"%1\". wp_get 3d poses").arg(wanted.left(30)));
        }
        if (verb == "turntable" || (verb == "key" && w.value(1) == "camera")) {
            if (verb == "turntable" ? !space::turntable(doc, layer) : !space::keyCamera(doc, layer))
                return bad(QStringLiteral("this needs an animation with frames"));
            return { QStringLiteral("ok") };
        }
        if (verb == "key" && w.value(1) == "light") {
            const QString n = w.size() > 2 ? w[2] : QStringLiteral("2");
            const QStringList paths { "light/" + n + "/az", "light/" + n + "/el", "light/" + n + "/strength" };
            return space::keyValues(doc, layer, paths) ? Reply { QStringLiteral("ok") } : bad(QStringLiteral("no such light"));
        }
        if (verb == "sky") {
            // The sky, the sun or moon in it, and the light that comes from there.
            struct Sky {
                const char *id, *top, *low, *light, *disc;
                double az, el, strength, ambient;
            };
            static const Sky skies[] = {
                { "day", "#6fb0ee", "#e2f1ff", "#fff3dc", "#fff6c8", 150, 16, 1.0, 0.4 },
                { "morning", "#8fb4e8", "#ffd9b0", "#ffd8a8", "#fff0b8", 190, 9, 0.9, 0.38 },
                { "evening", "#4a4a90", "#ffaa68", "#ffa860", "#ffd080", 160, 8, 1.0, 0.35 },
                { "night", "#0b1230", "#324478", "#93aaff", "#e8eeff", 165, 14, 0.65, 0.22 },
            };
            const Sky *sky = nullptr;
            for (const Sky &k : skies)
                if (w.value(1) == QLatin1String(k.id))
                    sky = &k;
            if (!sky)
                return bad(QStringLiteral("3d sky day|morning|evening|night [az=] [el=] [moon] [disc=2.2]"));
            double az = sky->az, el = sky->el, disc = 2.2;
            bool moon = false;
            for (const QString &word : w.mid(2)) {
                const QString key = word.section(QLatin1Char('='), 0, 0);
                bool ok = true;
                const double v = word.section(QLatin1Char('='), 1).toDouble(&ok);
                if (word == QLatin1String("moon"))
                    moon = true;
                else if (ok && key == QLatin1String("az"))
                    az = v;
                else if (ok && key == QLatin1String("el"))
                    el = v;
                else if (ok && key == QLatin1String("disc"))
                    disc = v;
                else
                    return bad(QStringLiteral("3d sky: not \"%1\"").arg(word.left(20)));
            }
            const QString script = QStringLiteral("env sky=1 top=%1 low=%2 ambient=%3 disc=%4 moon=%5 disc_color=%6\n"
                                                  "lt 2 az=%7 el=%8 color=%9 strength=%10")
                                       .arg(QLatin1String(sky->top), QLatin1String(sky->low))
                                       .arg(sky->ambient)
                                       .arg(disc)
                                       .arg(moon ? 1 : 0)
                                       .arg(QLatin1String(sky->disc))
                                       .arg(az)
                                       .arg(el)
                                       .arg(QLatin1String(sky->light))
                                       .arg(sky->strength);
            return apply(script);
        }
        if (verb == "savepose" || verb == "key" || verb == "unkey") {
            const bool save = verb == "savepose";
            const QString name = save ? (w.size() > 2 ? w[1] : QString()) : w.value(1);
            const QJsonObject o = find(*now, name, true);
            const int id = o.isEmpty() ? find(*now, name, false).value("id").toInt() : o.value("id").toInt();
            if (!id)
                return bad(QStringLiteral("no such object"));
            if (save)
                return space::savePose(*now, id, w.last()) ? Reply { QStringLiteral("ok") } : bad(QStringLiteral("the pose could not be saved"));
            if (verb == "key" ? !space::keyObject(doc, layer, id) : !space::removeKeys(doc, layer, id))
                return bad(QStringLiteral("nothing to key here"));
            return { QStringLiteral("ok") };
        }
        if (verb == "keep") {
            const int id = find(*now, w.value(1), false).value("id").toInt();
            if (!id || w.size() < 3 || !space::saveObject(doc, id, w[2], &error))
                return bad(error.isEmpty() ? QStringLiteral("3d keep OBJECT NAME") : error);
            return { QStringLiteral("ok own:%1").arg(w[2]) };
        }
        if (verb == "paint") {
            const int painted = space::paintDrawing(doc, &error);
            if (!painted)
                return bad(error);
            return { QStringLiteral("ok %1 painted").arg(painted) };
        }
        if (verb == "export") {
            QString why;
            const QString path = exportPath(w.value(1), &why);
            if (path.isEmpty())
                return bad(why);
            QByteArray report;
            const QString options = w.value(2) == "selected" ? QStringLiteral("selected=1") : QString();
            if (!now->exportModel(path, options, &report, &error))
                return bad(error);
            return { QStringLiteral("ok %1").arg(w.value(1)) };
        }
        if (verb == "draw") {
            if (!space::turnIntoDrawing(doc, layer, &error))
                return bad(error);
            // As the button does: on to drawing.
            if (ctx.tools && ctx.tools->currentTool() && ctx.tools->currentTool()->id() == QLatin1String("space"))
                ctx.tools->setCurrentTool(QStringLiteral("brush"));
            return { QStringLiteral("ok") };
        }
        if (verb == "guides") {
            if (!space::perspectiveGuides(doc, layer, &error))
                return bad(error);
            return { QStringLiteral("ok") };
        }
        if (verb == "match") {
            // Four lines, x1 y1 x2 y2 each, in page units of 0..1000.
            if (w.size() != 17)
                return bad(QStringLiteral("3d match then 16 numbers: 2 lines along x, 2 along z, each x1 y1 x2 y2 of 0..1000"));
            const Scene &scene = doc.scene();
            const QTransform toStage = scene.cameraToOutput(doc.currentFrame()).inverted();
            QVector<QLineF> lines;
            for (int i = 1; i < 17; i += 4) {
                const auto point = [&](int at) {
                    return toStage.map(QPointF(w[at].toDouble() * scene.width / 1000, w[at + 1].toDouble() * scene.height / 1000));
                };
                lines << QLineF(point(i), point(i + 2));
            }
            if (!space::matchCamera(doc, layer, lines, &error))
                return bad(error);
            return { QStringLiteral("ok") };
        }
        if (verb == "look") {
            static const QMap<QString, std::pair<double, double>> sides { { "front", { 0, 0 } }, { "back", { 180, 0 } },
                { "right", { 90, 0 } }, { "left", { -90, 0 } }, { "top", { 0, 89.9 } }, { "bottom", { 0, -89.9 } } };
            double az = 0, el = 0;
            if (const auto side = sides.constFind(w.value(1)); side != sides.cend()) {
                az = side->first, el = side->second;
            } else {
                bool a = false, e = false;
                az = w.value(1).toDouble(&a);
                el = w.value(2).toDouble(&e);
                if (!a || !e)
                    return bad(QStringLiteral("3d look front|back|left|right|top|bottom, or 3d look AZIMUTH ELEVATION"));
            }
            return apply(space::framingScript(*now, QSize(doc.scene().width, doc.scene().height), 0, &az, &el, 0.86, space::targetArea(doc, layer)));
        }
        if (verb == "frame") {
            const int id = w.size() > 1 ? find(*now, w[1], false).value("id").toInt() : 0;
            return apply(space::framingScript(*now, QSize(doc.scene().width, doc.scene().height), id, nullptr, nullptr, 0.86, space::targetArea(doc, layer)));
        }
        // A clip that runs goes by the frames of this project.
        if (verb == "clip" && rest.contains(QRegularExpression(QStringLiteral(" (start|speed|loop|from|to|step)=")))
            && !rest.contains(QLatin1String(" fps=")))
            return apply(rest + QStringLiteral(" fps=%1").arg(doc.scene().fps));
        return apply(rest);
    }

} // namespace

bool isSpaceOperation(const QString &verb) { return verb == QLatin1String("3d"); }

Reply spaceOperation(const AppContext &ctx, const QString &line, int frame)
{
    Document &doc = *ctx.doc;
    doc.setCurrentFrame(frame);
    const QString rest = line.section(QLatin1Char(' '), 1).trimmed();
    const QStringList w = words(rest);
    if (w.isEmpty())
        return bad(QStringLiteral("3d add|pose|look|load|... (wp_help 3d)"));
    const Uid before = doc.currentLayerUid();
    const Reply reply = run(ctx, doc, w, rest);
    // Drawing goes on where it was (after "draw" on the new lines).
    if (const Layer *l = doc.scene().findLayer(before); l && !space::isSpaceLayer(l) && w.value(0) != "draw")
        doc.setCurrentLayer(before);
    return reply;
}

Reply describeSpace(Document &doc, const QString &what)
{
    if (what == QLatin1String("poses")) {
        QStringList out;
        for (const space::Pose &p : space::poses())
            out << (p.own ? QLatin1Char('"') + p.id + QLatin1Char('"') : p.id);
        return { out.join(QLatin1Char(' ')) };
    }
    const Layer *l = doc.scene().findLayer(space::activeLayer(doc));
    if (!space::isSpaceLayer(l))
        return { QStringLiteral("no 3D layer") };
    const auto now = space::posed(*l, doc.currentFrame());
    const QJsonObject all = space::outline(*now);
    if (!what.isEmpty()) {
        const QJsonObject o = find(*now, what, false);
        if (o.isEmpty())
            return bad(QStringLiteral("no object \"%1\"").arg(what.left(30)));
        const int id = o.value("id").toInt();
        QStringList out { QStringLiteral("%1 \"%2\" pos %3 rot %4 scale %5")
                              .arg(id)
                              .arg(o.value("name").toString(), three(space::vecOf(o.value("pos"))),
                                  three(space::vecOf(o.value("rot"))), three(space::vecOf(o.value("scl")))) };
        if (space::isFigure(o)) {
            QStringList joints;
            for (const QJsonValue &v : space::bones(*now, id)) {
                const QJsonObject b = v.toObject();
                const QString human = b.value("human").toString();
                // The joints one poses by; fingers are left out.
                if (human.contains("Thumb") || human.contains("Index") || human.contains("Middle")
                    || human.contains("Ring") || human.contains("Little"))
                    continue;
                joints << b.value("name").toString() + QLatin1Char(' ') + three(space::vecOf(b.value("head")));
            }
            out << QStringLiteral("joints (world metres): ") + joints.join("; ");
            QStringList clips;
            for (const QJsonValue &v : o.value("clips").toArray())
                clips << QStringLiteral("\"%1\" %2s").arg(v.toObject().value("name").toString(), n2(v.toObject().value("length").toDouble()));
            if (!clips.isEmpty())
                out << QStringLiteral("clips: ") + clips.join(", ");
            if (const QStringList faces = o.value("expression_shapes").toObject().keys(); !faces.isEmpty())
                out << QStringLiteral("expressions: ") + faces.join(' ');
        } else {
            out << QStringLiteral("points %1 faces %2").arg(o.value("points").toInt()).arg(o.value("faces").toInt());
            int i = 0;
            for (const QJsonValue &v : o.value("modifiers").toArray()) {
                const QJsonObject m = v.toObject();
                out << QStringLiteral("mod %1 %2%3").arg(i++).arg(m.value("kind").toString(), m.value("on").toBool(true) ? "" : " off");
            }
        }
        return { out.join(QLatin1Char('\n')) };
    }
    const QJsonObject c = all.value("camera").toObject();
    const Vec eye = space::vecOf(c.value("eye")), target = space::vecOf(c.value("target"));
    const Vec d = space::normalised(space::operator-(eye, target));
    const double pi = 3.14159265358979323846;
    QStringList out { QStringLiteral("cam az %1 el %2 dist %3 lens %4 target %5 (metres, y up)")
                          .arg(n2(std::atan2(d[0], d[2]) * 180 / pi), n2(std::asin(d[1]) * 180 / pi),
                              n2(space::length(space::operator-(eye, target))), n2(c.value("lens").toDouble()), three(target)) };
    const QJsonArray objects = all.value("objects").toArray();
    for (int i = 0; i < objects.size() && i < 40; ++i) {
        const QJsonObject o = objects.at(i).toObject();
        out << QStringLiteral("%1 \"%2\" %3 %4%5")
                   .arg(o.value("id").toInt())
                   .arg(o.value("name").toString(), o.value("type").toString(), three(space::vecOf(o.value("pos"))),
                       o.value("visible").toBool() ? "" : " hidden");
    }
    if (objects.size() > 40)
        out << QStringLiteral("and %1 more").arg(objects.size() - 40);
    return { out.join(QLatin1Char('\n')) };
}

QString spaceHelp()
{
    return QStringLiteral(
        "Metres, y up, figures face +z. Lines start 3d:\n"
        "add mannequin|hand|cube|sphere|cylinder|cone|plane|torus|capsule|stairs|arch|room|window|door|desk|chair|"
        "staircase|street|tree|fence [at X Y Z]; text \"WORD\"; load FILE (alone); keep NAME AS -> add own:AS\n"
        "pose [NAME] sit (wp_get 3d poses); savepose [NAME] AS; pose NAME mirror|reset|head 0 30 0\n"
        "grab NAME rightHand|leftFoot|hips|head|chest X Y Z; hand NAME L|R fist|open|point|grip; figure NAME heads=5\n"
        "xf NAME pos= rot= scl=; obj -|dup|name|parent|hide NAME\n"
        "look front|top|AZ EL; frame [NAME]; cam az= el= dist= lens=; mat NAME color=#rrggbb steps=3 mode=toon|metal|glass; "
        "line width=3 hidden=1; env ground=1 sky=1 rim=.6\n"
        "lt + point|spot|window|sun pos= aim= color= strength= range= cone= dark= only=A,B; lt 2 az= el= (2: the sun)\n"
        "sky day|morning|evening|night [az= el= moon]: sun/moon seen, lights; key light [N]\n"
        "clip NAME CLIP start=FRAME speed=1 loop=1 from=S to=S step=2 (time=S still; none); "
        "clip NAME copy OTHER; expr NAME happy 1; shape NAME smile .5\n"
        "pull [DEPTH] / turn: current drawing's closed shapes made solid / turned\n"
        "paint: drawing over a model goes onto its texture\n"
        "export NAME.glb|obj|stl [selected] \n"
        "key [NAME]; key camera (2 frames: a walk); turntable; draw (drawing layers); guides; match 16 numbers\n"
        "model: obj + cube name=A at=0,0,0; obj sel A; sel mode f; sel f 0,2; ext .3|ins .1|bev .05 2|cut 1 edge=a:b|sub 1|mod + mir x. "
        "All engine operations work. wp_get 3d; wp_see. set tool.grid|snap|drag.");
}

namespace {

    // A single line that takes a while: the window goes on meanwhile, and the
    // person or the caller can cancel.
    class BesideJob : public Job {
    public:
        struct State {
            bool done = false;
            QString said;
            bool error = false;
        };
        std::shared_ptr<State> state = std::make_shared<State>();
        space::Cancel stop;
        bool edits = true;
        bool step(int ms) override
        {
            if (ms < 0)
                while (!state->done)
                    QCoreApplication::processEvents(QEventLoop::WaitForMoreEvents, 50);
            return state->done;
        }
        QJsonObject result() override { return textResult(state->said, state->error); }
        void cancel(const QString &) override
        {
            if (stop)
                *stop = true;
        }
        bool editsScene() const override { return edits; }
    };

    std::unique_ptr<Job> besideJob(const AppContext &ctx, const QStringList &w, QString *error)
    {
        const QString verb = w.value(1);
        auto job = std::make_unique<BesideJob>();
        const auto answer = [state = job->state](const QString &why, const QString &good) {
            state->done = true;
            state->error = !why.isEmpty();
            state->said = why.isEmpty() ? good : why;
        };
        if (verb == QLatin1String("paint")) {
            job->stop = space::paintDrawingLater(ctx, [answer](int painted, const QString &why) {
                answer(why, QStringLiteral("ok %1 painted").arg(painted));
            });
        } else if (verb == QLatin1String("draw")) {
            job->stop = space::turnIntoDrawingLater(ctx, [answer](const QString &why) { answer(why, QStringLiteral("ok")); });
        } else if (verb == QLatin1String("export")) {
            const QString path = exportPath(w.value(2), error);
            if (path.isEmpty())
                return nullptr;
            job->edits = false;
            const QString options = w.value(3) == QLatin1String("selected") ? QStringLiteral("selected=1") : QString();
            job->stop = space::exportModelLater(ctx, path, options,
                [answer, name = w.value(2)](const QString &why) { answer(why, QStringLiteral("ok %1").arg(name)); });
        } else {
            return nullptr;
        }
        return job;
    }

    class LoadJob : public Job {
    public:
        LoadJob(const AppContext &ctx, const QString &path)
            : m_name(QFileInfo(path).fileName())
        {
            m_layer = ctx.doc->currentLayerUid();
            m_doc = ctx.doc;
            space::importModels(ctx, { path }, [done = m_done, came = m_came](int n) {
                *came = n;
                *done = true;
            });
        }
        bool step(int ms) override
        {
            if (ms < 0) {
                while (!*m_done)
                    QCoreApplication::processEvents(QEventLoop::WaitForMoreEvents, 50);
            }
            if (!*m_done)
                return false;
            if (const Layer *l = m_doc->scene().findLayer(m_layer); l && !space::isSpaceLayer(l))
                m_doc->setCurrentLayer(m_layer);
            return true;
        }
        QJsonObject result() override
        {
            return textResult(*m_came ? QStringLiteral("ok %1").arg(m_name) : QStringLiteral("%1 could not be read").arg(m_name), !*m_came);
        }
        void cancel(const QString &) override { space::cancelImports(); }
        bool editsScene() const override { return true; }
        QString progress() const override { return QStringLiteral("reading %1").arg(m_name); }

    private:
        QString m_name;
        Document *m_doc = nullptr;
        Uid m_layer = 0;
        std::shared_ptr<bool> m_done = std::make_shared<bool>(false);
        std::shared_ptr<int> m_came = std::make_shared<int>(0);
    };

} // namespace

std::unique_ptr<Job> spaceLoadJob(const AppContext &ctx, const QString &script, QString *error)
{
    const QString line = script.trimmed();
    if (line.contains(QLatin1Char('\n')))
        return nullptr;
    const QStringList w = words(line);
    if (w.value(0) != QLatin1String("3d"))
        return nullptr;
    if (w.value(1) != QLatin1String("load"))
        return besideJob(ctx, w, error);
    const QString folder = filesFolder();
    const QString name = line.section(QLatin1Char(' '), 2).remove(QLatin1Char('"')).trimmed();
    if (folder.isEmpty()) {
        *error = QStringLiteral("files are off: the user chooses an MCP folder in the settings");
        return nullptr;
    }
    // Inside the folder the user chose, and nowhere else.
    const QFileInfo file(QDir(folder).filePath(name));
    const QString real = file.canonicalFilePath();
    if (real.isEmpty() || !real.startsWith(QFileInfo(folder).canonicalFilePath() + QLatin1Char('/'))
        || !space::isModelFile(real)) {
        *error = QStringLiteral("no model file \"%1\" in the MCP folder").arg(name.left(60));
        return nullptr;
    }
    return std::make_unique<LoadJob>(ctx, real);
}

} // namespace wp::agent
