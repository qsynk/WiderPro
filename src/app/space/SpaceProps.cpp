#include "app/space/SpaceProps.h"

#include "app/CommandRegistry.h"
#include "app/space/SpaceDoc.h"
#include "app/space/SpaceInsert.h"
#include "app/space/SpaceWhere.h"
#include "core/Document.h"
#include "tools/ToolManager.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonObject>
#include <QSet>
#include <QStandardPaths>
#include <QUndoStack>

#include <cmath>

namespace wp::space {

namespace {

    QString say(const char *text) { return QCoreApplication::translate("wp::Space", text); }

    // The parts of a prop as operations. Boxes are given by their size and
    // the middle of their underside.
    struct Maker {
        QStringList lines;

        void box(double w, double h, double d, double x, double y, double z, const char *colour, double turn = 0)
        {
            lines << QStringLiteral("obj + cube w=%1 h=%2 d=%3 at=%4,%5,%6 rot=0,%7,0 color=%8")
                         .arg(w).arg(h).arg(d).arg(x).arg(y + h / 2).arg(z).arg(turn).arg(QLatin1String(colour));
        }
        void post(double r, double h, double x, double y, double z, const char *colour)
        {
            lines << QStringLiteral("obj + cyl r=%1 h=%2 seg=16 at=%3,%4,%5 color=%6")
                         .arg(r).arg(h).arg(x).arg(y + h / 2).arg(z).arg(QLatin1String(colour));
        }
        void ball(double r, double x, double y, double z, const char *colour)
        {
            lines << QStringLiteral("obj + ico r=%1 level=2 at=%2,%3,%4 color=%5")
                         .arg(r).arg(x).arg(y).arg(z).arg(QLatin1String(colour));
        }
        // A wall along x (or along z with `turned`) with one opening, in one
        // piece so that no seams are drawn across it.
        void wall(double length, double high, double thick, double x, double z, bool turned,
            double from, double wide, double bottom, double top, const char *colour)
        {
            if (turned) // Turned a quarter, its own x runs towards -z
                from = length - from - wide;
            const double left = -length / 2, a = left + from, b = a + wide;
            const auto point = [](double px, double py) { return QStringLiteral("%1,%2").arg(px).arg(py); };
            QString outline, hole;
            if (bottom <= 0) // A doorway: a notch from below
                outline = QStringList { point(left, 0), point(a, 0), point(a, top), point(b, top), point(b, 0),
                    point(-left, 0), point(-left, high), point(left, high) }.join(QLatin1Char(';'));
            else {
                outline = QStringList { point(left, 0), point(-left, 0), point(-left, high), point(left, high) }.join(QLatin1Char(';'));
                hole = QStringLiteral(" holes=") + QStringList { point(a, bottom), point(b, bottom), point(b, top), point(a, top) }.join(QLatin1Char(';'));
            }
            lines << QStringLiteral("obj + outline pts=%1%2 depth=%3 at=%4,0,%5 rot=0,%6,0 color=%7")
                         .arg(outline, hole).arg(thick).arg(x).arg(z).arg(turned ? 90 : 0).arg(QLatin1String(colour));
        }
    };

    const char *const kWood = "#b98a5a", *const kDarkWood = "#8a6140", *const kWall = "#e8e0d0",
                      *const kWhite = "#f2f2ee", *const kGlass = "#a8c8de", *const kMetal = "#9aa0a8";

    void window(Maker &m, double x, double y, double z)
    {
        const double w = 1.2, h = 1.1, t = 0.08;
        m.box(w, t, 0.14, x, y, z, kWhite);
        m.box(w, t, 0.14, x, y + h - t, z, kWhite);
        m.box(t, h - 2 * t, 0.14, x - w / 2 + t / 2, y + t, z, kWhite);
        m.box(t, h - 2 * t, 0.14, x + w / 2 - t / 2, y + t, z, kWhite);
        m.box(0.04, h - 2 * t, 0.06, x, y + t, z, kWhite);
        m.box(w - 2 * t, 0.04, 0.06, x, y + h * 0.58, z, kWhite);
        m.box(w - 2 * t, h - 2 * t, 0.012, x, y + t, z - 0.02, kGlass);
        m.box(w + 0.16, 0.05, 0.22, x, y - 0.05, z + 0.04, kWhite);
    }

    void door(Maker &m, double x, double z)
    {
        m.box(0.1, 2.1, 0.16, x - 0.5, 0, z, kDarkWood);
        m.box(0.1, 2.1, 0.16, x + 0.5, 0, z, kDarkWood);
        m.box(1.1, 0.1, 0.16, x, 2.1, z, kDarkWood);
        m.box(0.9, 2.1, 0.06, x, 0, z, kWood);
        m.box(0.62, 0.7, 0.03, x, 0.2, z + 0.035, kDarkWood);
        m.box(0.62, 0.8, 0.03, x, 1.1, z + 0.035, kDarkWood);
        m.ball(0.04, x + 0.33, 1.02, z + 0.09, kMetal);
    }

    void chair(Maker &m)
    {
        for (const double x : { -0.2, 0.2 }) {
            m.box(0.05, 0.43, 0.05, x, 0, 0.19, kDarkWood);
            m.box(0.05, 0.92, 0.05, x, 0, -0.19, kDarkWood);
        }
        m.box(0.46, 0.05, 0.44, 0, 0.43, 0, kWood);
        m.box(0.44, 0.12, 0.03, 0, 0.78, -0.19, kWood);
        m.box(0.44, 0.06, 0.03, 0, 0.62, -0.19, kWood);
    }

    void desk(Maker &m)
    {
        m.box(1.4, 0.05, 0.7, 0, 0.71, 0, kWood);
        for (const double x : { -0.64, 0.64 })
            for (const double z : { -0.29, 0.29 })
                m.box(0.06, 0.71, 0.06, x, 0, z, kDarkWood);
        m.box(0.42, 0.4, 0.6, 0.4, 0.3, 0, kWood);
        for (const double y : { 0.4, 0.58 })
            m.box(0.14, 0.025, 0.03, 0.4, y, 0.315, kMetal);
    }

    void stairs(Maker &m)
    {
        for (int i = 0; i < 12; ++i) {
            m.box(1.1, 0.18 * (i + 1), 0.28, 0, 0, 1.54 - 0.28 * i, kWall);
            m.box(1.14, 0.03, 0.3, 0, 0.18 * (i + 1), 1.55 - 0.28 * i, kWood);
        }
        for (const double x : { -0.53, 0.53 })
            for (int i = 0; i < 12; i += 3)
                m.post(0.022, 0.9, x, 0.18 * (i + 1), 1.54 - 0.28 * i, kDarkWood);
    }

    void tree(Maker &m, double x, double z, double k)
    {
        m.lines << QStringLiteral("obj + cone r=%1 top=%2 h=%3 seg=10 at=%4,%5,%6 color=%7")
                       .arg(0.2 * k).arg(0.11 * k).arg(1.6 * k).arg(x).arg(0.8 * k).arg(z).arg(QLatin1String(kDarkWood));
        m.ball(0.8 * k, x, 2.1 * k, z, "#6f9a58");
        m.ball(0.55 * k, x - 0.6 * k, 1.8 * k, z + 0.1 * k, "#628c4e");
        m.ball(0.58 * k, x + 0.62 * k, 1.9 * k, z - 0.05 * k, "#7aa862");
        m.ball(0.5 * k, x + 0.1 * k, 2.75 * k, z, "#7aa862");
    }

    void fence(Maker &m)
    {
        for (int i = 0; i <= 16; ++i) {
            const double x = -2.0 + i * 0.25;
            m.box(0.09, 0.9, 0.03, x, 0, 0, kWhite);
            m.lines << QStringLiteral("obj + cone r=0.064 h=0.09 seg=4 at=%1,0.945,0 rot=0,45,0 color=%2").arg(x).arg(QLatin1String(kWhite));
        }
        for (const double y : { 0.22, 0.66 })
            m.box(4.1, 0.07, 0.03, 0, y, -0.03, kWhite);
    }

    // A house with a pitched roof, its front towards `face` (1 or -1 along x).
    void house(Maker &m, double x, double z, double w, double h, int face, const char *colour, const char *roof)
    {
        const double deep = 4;
        m.box(deep, h, w, x, 0, z, colour);
        m.lines << QStringLiteral("obj + outline pts=%1,0;0,%2;%3,0 depth=%4 at=%5,%6,%7 rot=0,0,0 color=%8")
                       .arg(-deep / 2 - 0.25).arg(1.4).arg(deep / 2 + 0.25).arg(w + 0.3)
                       .arg(x).arg(h).arg(z).arg(QLatin1String(roof));
        const double front = x + face * (deep / 2 + 0.02);
        for (double y = 1.0; y + 1.0 < h; y += 1.9)
            for (const double at : { -w / 4, w / 4 }) {
                if (y < 1.5 && at < 0) {
                    m.box(0.08, 2.0, 0.9, front, 0, z + at, kDarkWood);
                    continue;
                }
                m.box(0.06, 1.0, 1.0, front, y, z + at, kWhite);
                m.box(0.08, 0.84, 0.84, front, y + 0.08, z + at, kGlass);
                m.box(0.1, 0.84, 0.05, front, y + 0.08, z + at, kWhite);
            }
    }

    void street(Maker &m)
    {
        m.box(5, 0.02, 24, 0, -0.02, -6, "#8d9096");
        for (const double x : { -3.3, 3.3 })
            m.box(1.6, 0.12, 24, x, -0.02, -6, "#c4c2bc");
        for (int i = 0; i < 9; ++i)
            m.box(0.15, 0.012, 1.4, 0, 0, 4.5 - i * 2.6, kWhite);
        const char *const walls[] = { "#e6d3b3", "#d5c9c4", "#c9d4c1", "#e3c3b0", "#cdd3de", "#ead9a8" };
        const char *const roofs[] = { "#9a5b48", "#6b6e78", "#7d5a44", "#5f7a72" };
        double z = 3;
        for (int i = 0; i < 4; ++i) {
            const double w = 4.2 + (i % 3) * 0.5;
            house(m, -6.1, z - w / 2, w, i % 2 ? 5.0 : 3.4, 1, walls[i], roofs[i]);
            house(m, 6.1, z - w / 2 - 0.8, w, i % 2 ? 3.2 : 4.8, -1, walls[i + 2], roofs[(i + 1) % 4]);
            z -= w + 0.9;
        }
        for (const double at : { 1.0, -9.0 })
            m.post(0.06, 4.0, 2.8, 0, at, kMetal);
    }

    void room(Maker &m)
    {
        m.box(5, 0.06, 4, 0, -0.06, 0, "#c9a67c");
        for (int i = -2; i <= 2; ++i)
            m.box(0.004, 0.001, 4, i * 0.9, 0, 0, kDarkWood);
        m.wall(5, 2.7, 0.15, 0, -2.075, false, 2.7, 1.2, 0.95, 2.05, kWall);
        m.wall(4, 2.7, 0.15, -2.575, 0, true, 2.3, 1.1, 0, 2.2, "#ded4c2");
        window(m, 0.8, 0.95, -2.075);
        Maker side;
        door(side, 0, 0);
        // The door stands in the side wall: turned a quarter.
        for (const QString &line : std::as_const(side.lines)) {
            QString turned = line;
            const int at = turned.indexOf(QLatin1String("at=")) + 3;
            const QString place = turned.mid(at, turned.indexOf(QLatin1Char(' '), at) - at);
            const QStringList n = place.split(QLatin1Char(','));
            turned.replace(at, place.size(), QStringLiteral("%1,%2,%3").arg(-2.575 + n[2].toDouble()).arg(n[1]).arg(0.85 - n[0].toDouble()));
            if (turned.contains(QLatin1String("rot=0,0,0")))
                turned.replace(QLatin1String("rot=0,0,0"), QLatin1String("rot=0,90,0"));
            m.lines << turned;
        }
        m.box(4.85, 0.09, 0.02, 0, 0, -1.99, kWhite);
    }

    struct Made {
        const char *id, *name;
        void (*make)(Maker &);
        double azimuth, elevation;
        const char *camera = nullptr; // Where one stands to see it
        // One stands in it (a street, a room): it comes round what is there
        // already instead of beside it.
        bool surrounds = false;
    };

    const Made kMade[] = {
        { "room", QT_TRANSLATE_NOOP("wp::Space", "Room"), room, 25, 18, nullptr, true },
        { "window", QT_TRANSLATE_NOOP("wp::Space", "Window"), [](Maker &m) { window(m, 0, 0.95, 0); }, 25, 8 },
        { "door", QT_TRANSLATE_NOOP("wp::Space", "Door"), [](Maker &m) { door(m, 0, 0); }, 25, 8 },
        { "desk", QT_TRANSLATE_NOOP("wp::Space", "Desk"), desk, 30, 22 },
        { "chair", QT_TRANSLATE_NOOP("wp::Space", "Chair"), chair, 35, 18 },
        { "staircase", QT_TRANSLATE_NOOP("wp::Space", "Staircase"), stairs, 40, 15 },
        { "street", QT_TRANSLATE_NOOP("wp::Space", "Street"), street, 0, 7,
            "cam eye=0.9,1.6,9 target=0.2,2.1,-4 lens=28", true },
        { "tree", QT_TRANSLATE_NOOP("wp::Space", "Tree"), [](Maker &m) { tree(m, 0, 0, 1); }, 20, 8 },
        { "fence", QT_TRANSLATE_NOOP("wp::Space", "Fence"), fence, 25, 12 },
    };

    QString &folder()
    {
        static QString f;
        return f;
    }

    QString propFolder()
    {
        return folder().isEmpty()
            ? QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/objects3d")
            : folder();
    }

    QString fileOf(const QString &id) { return propFolder() + QLatin1Char('/') + id.mid(4) + QStringLiteral(".glb"); }

    // The new object goes where there is room, and the camera shows it.
    int finish(Document &doc, Uid layer, std::shared_ptr<Scene3D> next, const QSet<int> &old,
        const QString &name, double azimuth, double elevation, const char *camera, bool surrounds)
    {
        QStringList parts, groups;
        double right = -1e30, z = 0;
        Vec low3 { 1e30, 1e30, 1e30 }, high3 { -1e30, -1e30, -1e30 }; // Of what is there
        for (const QJsonValue &v : objects(*next)) {
            const QJsonObject o = v.toObject();
            const int id = o.value("id").toInt();
            if (old.contains(id)) {
                const QJsonArray box = o.value("box").toArray();
                if (!box.isEmpty() && o.value("visible").toBool()) {
                    const Vec low = vecOf(box.at(0)), high = vecOf(box.at(1));
                    for (int i = 0; i < 3; ++i) {
                        low3[i] = std::min(low3[i], low[i]);
                        high3[i] = std::max(high3[i], high[i]);
                    }
                    if (high[0] > right)
                        right = high[0], z = (low[2] + high[2]) / 2;
                }
            } else if (o.value("type").toString() == QLatin1String("mesh")) {
                parts << QString::number(id);
            } else {
                groups << QString::number(id);
            }
        }
        if (parts.isEmpty())
            return 0;
        QString script;
        if (parts.size() > 1)
            script = QStringLiteral("obj join %1\n").arg(parts.join(QLatin1Char(' ')));
        // What a file hung them on goes; the place in the world stays.
        script += QStringLiteral("obj parent %1 0\n").arg(parts.first());
        for (const QString &g : std::as_const(groups))
            script += QStringLiteral("obj - %1\n").arg(g);
        script += QStringLiteral("obj name %1 %2\nobj sel %1").arg(parts.first(), quoted(name));
        if (!next->apply(script))
            return 0;
        const int made = parts.first().toInt();
        const bool there = right > -1e30;
        const Vec middle = there ? (low3 + high3) * 0.5 : Vec { 0, 0, 0 };
        if (there) {
            const QJsonObject o = space::object(*next, made);
            const QJsonArray box = o.value("box").toArray();
            const Vec pos = vecOf(o.value("pos"));
            const Vec to = surrounds ? Vec { pos[0] + middle[0], pos[1], pos[2] + middle[2] }
                                     : Vec { pos[0] + right + 0.25 - vecOf(box.at(0))[0], pos[1], pos[2] + z };
            next->apply(QStringLiteral("xf %1 pos=%2").arg(made).arg(commas(to)));
        }
        const QString text = say("Add %1").arg(name);
        commit(doc, layer, std::move(next), text);
        const Layer *l = doc.scene().findLayer(layer);
        const QSize frame(doc.scene().width, doc.scene().height);
        const QRectF area = targetArea(doc, layer);
        // A view of its own for the first thing, and round what is there so
        // that it stays in sight.
        const bool view = !there || surrounds;
        QString shot;
        if (camera && view) {
            // A place to stand: down the street towards what is there. The lens
            // and the middle of the picture go into the part looked at.
            const QString lens = QString::number(28.0 * std::min(area.height(), area.width()) / frame.height(), 'f', 2);
            const QString shift = commas({ (frame.width() / 2.0 - area.center().x()) / frame.height(),
                                             (area.center().y() - frame.height() / 2.0) / frame.height(), 0 })
                                      .section(QLatin1Char(','), 0, 1);
            shot = there
                ? QStringLiteral("cam eye=%1 target=%2 lens=%3 shift=%4")
                      .arg(commas({ middle[0] + 0.7, 1.6, middle[2] + 7 }),
                          commas({ middle[0] + 0.1, 1.5, middle[2] - 4 }), lens, shift)
                : QString::fromLatin1(camera).section(QStringLiteral(" lens="), 0, 0)
                      + QStringLiteral(" lens=%1 shift=%2").arg(lens, shift);
        } else {
            shot = framingScript(*posed(*l, doc.currentFrame()), frame, 0, view ? &azimuth : nullptr,
                view ? &elevation : nullptr, 0.82, area);
        }
        edit(doc, layer, shot, say("Show New Object"));
        return made;
    }

} // namespace

void setPropFolder(const QString &f) { folder() = f; }

QVector<Prop> props()
{
    QVector<Prop> out;
    for (const Made &m : kMade)
        out.push_back({ QString::fromLatin1(m.id), say(m.name) });
    for (const QFileInfo &file : QDir(propFolder()).entryInfoList({ QStringLiteral("*.glb") }, QDir::Files, QDir::Name))
        out.push_back({ QStringLiteral("own:") + file.completeBaseName(), file.completeBaseName(), true });
    return out;
}

int insertProp(Document &doc, const QString &id, QString *error)
{
    const Made *made = nullptr;
    for (const Made &m : kMade)
        if (id.compare(QLatin1String(m.id), Qt::CaseInsensitive) == 0)
            made = &m;
    const bool own = id.startsWith(QLatin1String("own:")) && QFileInfo::exists(fileOf(id));
    if (!made && !own) {
        if (error)
            *error = say("There is no such thing.");
        return 0;
    }
    const QString name = made ? say(made->name) : id.mid(4);
    doc.beginMacro(say("Add %1").arg(name));
    const Uid layer = layerForNew(doc);
    const Layer *l = doc.scene().findLayer(layer);
    int result = 0;
    if (isSpaceLayer(l)) {
        auto next = posed(*l, doc.currentFrame())->clone();
        QSet<int> old;
        for (const QJsonValue &v : objects(*next))
            old.insert(v.toObject().value("id").toInt());
        bool built = false;
        if (made) {
            Maker m;
            made->make(m);
            built = next->apply(m.lines.join(QLatin1Char('\n')), error);
        } else {
            built = next->importModel(fileOf(id), QString(), nullptr, error);
        }
        if (built)
            result = finish(doc, layer, std::move(next), old, name, made ? made->azimuth : 30,
                made ? made->elevation : 15, made ? made->camera : nullptr, made && made->surrounds);
    }
    doc.endMacro();
    if (!result)
        doc.undoStack()->undo();
    return result;
}

bool saveObject(Document &doc, int id, const QString &name, QString *error)
{
    const Layer *l = doc.scene().findLayer(activeLayer(doc));
    QString safe = name.simplified().left(60);
    for (const char c : { '/', '\\', ':', '*', '?', '"', '<', '>', '|', '.' })
        safe.remove(QLatin1Char(c));
    if (!isSpaceLayer(l) || safe.isEmpty() || object(*posed(*l, doc.currentFrame()), id).isEmpty()) {
        if (error)
            *error = say("Choose an object and give it a name.");
        return false;
    }
    auto copy = posed(*l, doc.currentFrame())->clone();
    if (!copy->apply(QStringLiteral("obj sel %1").arg(id), error))
        return false;
    QDir().mkpath(propFolder());
    return copy->exportModel(fileOf(QStringLiteral("own:") + safe), QStringLiteral("selected=1"), nullptr, error);
}

bool removeObject(const QString &id)
{
    return id.startsWith(QLatin1String("own:")) && QFile::remove(fileOf(id));
}

} // namespace wp::space

namespace wp {

namespace {
    void addProp(const AppContext &ctx, const char *id)
    {
        QString error;
        if (space::insertProp(*ctx.doc, QLatin1String(id), &error))
            space::openSpace(ctx);
        else if (ctx.tools)
            emit ctx.tools->message(error, 5000);
    }
} // namespace

#define WP_PROP(id, label, order, prop)                                                            \
    WP_REGISTER_COMMAND({ id, label, "Insert/3D/Scenery", order, {},                               \
        [](const AppContext &c) { addProp(c, prop); } })

WP_PROP("insert.3d.room", QT_TRANSLATE_NOOP("wp::Commands", "&Room"), 10, "room")
WP_PROP("insert.3d.window", QT_TRANSLATE_NOOP("wp::Commands", "&Window"), 20, "window")
WP_PROP("insert.3d.door", QT_TRANSLATE_NOOP("wp::Commands", "D&oor"), 30, "door")
WP_PROP("insert.3d.desk", QT_TRANSLATE_NOOP("wp::Commands", "&Desk"), 40, "desk")
WP_PROP("insert.3d.chair", QT_TRANSLATE_NOOP("wp::Commands", "&Chair"), 50, "chair")
WP_PROP("insert.3d.staircase", QT_TRANSLATE_NOOP("wp::Commands", "&Staircase"), 60, "staircase")
WP_PROP("insert.3d.street", QT_TRANSLATE_NOOP("wp::Commands", "S&treet"), 70, "street")
WP_PROP("insert.3d.tree", QT_TRANSLATE_NOOP("wp::Commands", "Tr&ee"), 80, "tree")
WP_PROP("insert.3d.fence", QT_TRANSLATE_NOOP("wp::Commands", "&Fence"), 90, "fence")

} // namespace wp
