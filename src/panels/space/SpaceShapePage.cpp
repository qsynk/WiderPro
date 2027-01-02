// The shape page of the 3D panel: choosing parts, the modelling steps with the
// amounts of the last one, modifiers and brushes.

#include "panels/space/SpaceForm.h"

#include "app/ActionManager.h"
#include "core/Document.h"

#include <QAction>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonObject>
#include <QLabel>
#include <QMenu>
#include <QSignalBlocker>
#include <QToolButton>

#include <cmath>

namespace wp::space {

namespace {

    QString tr3d(const char *text) { return QCoreApplication::translate("wp::Space", text); }

    using Step = SpaceTool::Step;

    class ShapePage : public SpaceForm {
    public:
        ShapePage(const AppContext &ctx, SpaceTool &tool, QWidget *parent)
            : SpaceForm(ctx, tool, parent)
        {
            m_object = tool.shapedObject();
            if (!m_object) {
                addNote(tr3d("Click an object on the canvas to shape it. A figure is posed instead."));
                buttons({ { tr3d("Add a cube"), "space/cube", {}, [] {
                                if (QAction *a = ActionManager::instance()->action("insert.3d.cube"))
                                    a->trigger();
                            } } },
                    1);
                return;
            }
            choose();
            steps();
            last();
            modifiers();
            sculpt();
        }

    private:
        double size() const
        {
            const Item *i = scene().item(m_object);
            if (!i || !i->boxed)
                return 1;
            const Vec d = i->high - i->low;
            return std::max({ d[0], d[1], d[2], 0.05 });
        }

        void select(const char *operation) { m_tool.select(QLatin1String(operation)); }

        void choose()
        {
            addSection(tr3d("Choose"));
            auto *pills = addButtonRow({}, { tr3d("Points"), tr3d("Edges"), tr3d("Faces") }, int(m_tool.element()),
                [this](int i) { m_tool.setElement(SpaceTool::Element(i)); });
            onUpdate([this, pills] { pills->setCurrent(int(m_tool.element())); });
            buttons({ { tr3d("All"), {}, {}, [this] { select("sel all"); } },
                        { tr3d("None"), {}, {}, [this] { select("sel none"); } },
                        { tr3d("Swap"), {}, tr3d("The others instead"), [this] { select("sel invert"); } },
                        { tr3d("More"), {}, {}, [this] { select("sel grow"); } },
                        { tr3d("Less"), {}, {}, [this] { select("sel less"); } },
                        { tr3d("Joined"), {}, tr3d("All that hangs together with it"), [this] { select("sel linked"); } },
                        { tr3d("Top"), {}, {}, [this] { select("sel facing up"); } },
                        { tr3d("Front"), {}, {}, [this] { select("sel facing front"); } },
                        { tr3d("Side"), {}, {}, [this] { select("sel facing right"); } } },
                3);
            QLabel *count = addNote({});
            onUpdate([this, count] {
                const int n = m_tool.chosenParts();
                count->setText(n ? tr3d("%1 chosen. Drag one to move them.").arg(n)
                                 : tr3d("Click a part, double click for its loop, Shift adds."));
            });
        }

        // A step with one amount.
        Button step(const QString &name, const QString &tip, const QString &line, const QString &label,
            double low, double high, double start, int decimals = 2)
        {
            return { name, {}, tip, [this, name, line, label, low, high, start, decimals] {
                        Step s;
                        s.name = name;
                        s.amounts = { { label, low, high, start, decimals } };
                        s.script = [line](const QVector<double> &v) { return line.arg(v[0]); };
                        m_tool.run(s);
                    } };
        }

        Button plain(const QString &name, const QString &tip, const QString &line)
        {
            return { name, {}, tip, [this, name, line] {
                        Step s;
                        s.name = name;
                        s.script = [line](const QVector<double> &) { return line; };
                        m_tool.run(s);
                    } };
        }

        void steps()
        {
            addSection(tr3d("Shape"));
            const double k = size();
            const Button extrude { tr3d("Pull out"), {}, tr3d("Extrude: a new piece grows from the chosen faces"), [this, k] {
                                      Step s;
                                      s.name = tr3d("Pull out");
                                      s.amounts = { { tr3d("Distance"), -k, k, k * 0.3, 2 } };
                                      s.script = [](const QVector<double> &v) { return QStringLiteral("ext %1").arg(v[0]); };
                                      m_tool.run(s);
                                  } };
            const Button inset { tr3d("Inset"), {}, tr3d("A smaller face inside each chosen one"), [this, k] {
                                    Step s;
                                    s.name = tr3d("Inset");
                                    s.amounts = { { tr3d("Width"), 0.0, k * 0.45, k * 0.1, 2 }, { tr3d("Depth"), -k * 0.5, k * 0.5, 0, 2 } };
                                    s.script = [](const QVector<double> &v) { return QStringLiteral("ins %1 d=%2").arg(v[0]).arg(v[1]); };
                                    m_tool.run(s);
                                } };
            const Button bevel { tr3d("Round edges"), {}, tr3d("Bevel the chosen edges; all of them when none is"), [this, k] {
                                    Step s;
                                    s.name = tr3d("Round edges");
                                    s.amounts = { { tr3d("Width"), 0.001, k * 0.3, k * 0.08, 3 }, { tr3d("Steps"), 1, 8, 2, 0 } };
                                    s.script = [](const QVector<double> &v) { return QStringLiteral("bev %1 %2").arg(v[0]).arg(std::lround(v[1])); };
                                    m_tool.run(s);
                                } };
            const Button cut { tr3d("Loop cut"), {}, tr3d("Choose an edge first: a cut goes round through it"), [this] {
                                  Step s;
                                  s.name = tr3d("Loop cut");
                                  s.amounts = { { tr3d("Cuts"), 1, 12, 1, 0 }, { tr3d("Slide"), -1, 1, 0, 2 } };
                                  s.script = [](const QVector<double> &v) { return QStringLiteral("cut %1 slide=%2").arg(std::lround(v[0])).arg(v[1]); };
                                  m_tool.run(s);
                              } };
            buttons({ extrude, inset, bevel, cut,
                { tr3d("Knife"), {}, tr3d("Draw a line across it"), [this] { m_tool.startKnife(); } },
                step(tr3d("More detail"), tr3d("Each face becomes four"), QStringLiteral("sub %1 smooth=1"), tr3d("Times"), 1, 4, 1, 0),
                step(tr3d("Smooth"), tr3d("Evens out the chosen points"), QStringLiteral("smooth %1 3"), tr3d("Amount"), 0, 1, 0.5),
                step(tr3d("Weld"), tr3d("Points closer than this become one"), QStringLiteral("merge %1"), tr3d("Distance"), 0.0001, k * 0.5, k * 0.01, 3),
                plain(tr3d("Fill"), tr3d("A face over the chosen edges"), QStringLiteral("fill")),
                plain(tr3d("Bridge"), tr3d("Faces between two chosen rings"), QStringLiteral("bridge")),
                plain(tr3d("Connect"), tr3d("An edge between two chosen points"), QStringLiteral("connect")),
                plain(tr3d("Separate"), tr3d("The chosen faces come loose"), QStringLiteral("split")),
                plain(tr3d("Delete"), {}, QStringLiteral("del")),
                plain(tr3d("Dissolve"), tr3d("Takes them away but keeps the surface"), QStringLiteral("diss")),
                plain(tr3d("Turn inside out"), {}, QStringLiteral("flip")),
                plain(tr3d("Sharp edge"), tr3d("Keeps an ink line there"), QStringLiteral("mark sharp")),
                plain(tr3d("Look smooth"), tr3d("Shaded as a round surface"), QStringLiteral("shade smooth")),
                plain(tr3d("Look flat"), tr3d("Every face shaded on its own"), QStringLiteral("shade flat")) });
        }

        void last()
        {
            const Step *s = m_tool.lastStep();
            if (!s || s->amounts.isEmpty())
                return;
            addSection(s->name);
            for (int i = 0; i < s->amounts.size(); ++i) {
                const Step::Amount &a = s->amounts[i];
                SliderSpin *slider = addSlider(a.label, a.min, a.max, a.value, a.decimals,
                    [this, i](double v) { m_tool.adjust(i, v); });
                connect(slider, &kit::SliderBar::editingFinished, this, [this] { m_tool.adjusted(); });
            }
        }

        QJsonArray mods() const { return object(*scene().space(), m_object).value(QLatin1String("modifiers")).toArray(); }

        bool modify(const QString &line)
        {
            return act(QStringLiteral("obj sel %1\n%2").arg(m_object).arg(line), tr3d("Modifier"));
        }

        static QString modName(const QString &kind)
        {
            static const std::pair<const char *, const char *> names[] = { { "mir", QT_TRANSLATE_NOOP("wp::Space", "Mirror") },
                { "arr", QT_TRANSLATE_NOOP("wp::Space", "Row of copies") }, { "circle", QT_TRANSLATE_NOOP("wp::Space", "Ring of copies") },
                { "sol", QT_TRANSLATE_NOOP("wp::Space", "Thickness") }, { "bev", QT_TRANSLATE_NOOP("wp::Space", "Round edges") },
                { "sub", QT_TRANSLATE_NOOP("wp::Space", "Smooth surface") }, { "bool", QT_TRANSLATE_NOOP("wp::Space", "Combine") },
                { "screw", QT_TRANSLATE_NOOP("wp::Space", "Spin round") }, { "dec", QT_TRANSLATE_NOOP("wp::Space", "Fewer faces") },
                { "bend", QT_TRANSLATE_NOOP("wp::Space", "Bend") }, { "twist", QT_TRANSLATE_NOOP("wp::Space", "Twist") },
                { "taper", QT_TRANSLATE_NOOP("wp::Space", "Taper") } };
            for (const auto &[key, name] : names)
                if (kind == QLatin1String(key))
                    return tr3d(name);
            return kind;
        }

        void add(const QPoint &at)
        {
            QMenu menu(this);
            const std::pair<const char *, const char *> kinds[] = { { "mir", "mod + mir x" }, { "arr", "mod + arr 3 1.2 0 0" },
                { "circle", "mod + circle n=6 radius=1.5" }, { "sol", "mod + sol 0.08" }, { "bev", "mod + bev 0.04 segs=2" },
                { "sub", "mod + sub 2" }, { "screw", "mod + screw angle=360" }, { "dec", "mod + dec 0.5" },
                { "bend", "mod + bend angle=60 axis=z" }, { "twist", "mod + twist angle=90" }, { "taper", "mod + taper factor=0.4" } };
            for (const auto &[kind, line] : kinds)
                menu.addAction(modName(QLatin1String(kind)), this, [this, line = line] { modify(QLatin1String(line)); });
            QMenu *combine = menu.addMenu(modName(QStringLiteral("bool")));
            const std::pair<const char *, QString> ways[] = { { "-", tr3d("Cut away") }, { "+", tr3d("Join") }, { "&", tr3d("Keep where both are") } };
            for (const Item &other : scene().items()) {
                if (other.id == m_object || other.figure || !other.mesh)
                    continue;
                QMenu *with = combine->addMenu(other.name);
                for (const auto &[op, text] : ways)
                    with->addAction(text, this, [this, op = op, id = other.id] {
                        modify(QStringLiteral("mod + bool %1 %2").arg(QLatin1String(op)).arg(id));
                    });
            }
            combine->setEnabled(!combine->isEmpty());
            menu.exec(at);
        }

        void modifiers()
        {
            const QJsonArray list = mods();
            addSection(tr3d("Modifiers"), list.isEmpty());
            for (int i = 0; i < list.size(); ++i) {
                const QJsonObject m = list.at(i).toObject();
                const QString kind = m.value(QLatin1String("kind")).toString();
                const bool on = m.value(QLatin1String("on")).toBool(true);
                auto *row = new QWidget(this);
                auto *h = new QHBoxLayout(row);
                h->setContentsMargins(kit::px(8), 0, 0, 0);
                h->setSpacing(0);
                auto *name = new QLabel(modName(kind), row);
                name->setEnabled(on);
                h->addWidget(name, 1);
                const auto small = [&](const char *iconName, const QString &tip, const std::function<void()> &run) {
                    auto *b = new kit::IconButton(QLatin1String(iconName), tip, row);
                    b->setExtent(22);
                    connect(b, &QToolButton::clicked, this, [run] { run(); });
                    h->addWidget(b);
                };
                small(on ? "space/view" : "space/off", on ? tr3d("Switch off") : tr3d("Switch on"),
                    [this, i, on] { modify(QStringLiteral("mod %1 %2").arg(on ? "off" : "on").arg(i)); });
                if (i > 0)
                    small("space/up", tr3d("Earlier"), [this, i] { modify(QStringLiteral("mod move %1 %2").arg(i).arg(i - 1)); });
                small("space/apply", tr3d("Make it real, with those before it"), [this, i] { modify(QStringLiteral("mod apply %1").arg(i)); });
                small("space/remove", tr3d("Remove"), [this, i] { modify(QStringLiteral("mod - %1").arg(i)); });
                addFullWidthWidget(row);
                settings(i, kind);
            }
            buttons({ { tr3d("Add modifier..."), "space/add", tr3d("A change that stays adjustable"),
                          [this] { add(QCursor::pos()); } } },
                1);
        }

        void settings(int at, const QString &kind)
        {
            const auto value = [this, at](const char *key, int part = -1) {
                // The settings are under the kind's own name.
                const QJsonObject s = mods().at(at).toObject().value(QLatin1String("settings")).toObject();
                const QJsonObject inner = s.begin() != s.end() ? s.begin().value().toObject() : QJsonObject();
                const QJsonValue v = inner.value(QLatin1String(key));
                return part < 0 ? v.toDouble() : v.toArray().at(part).toDouble();
            };
            const auto one = [this, at, value](const QString &label, const char *key, const char *word, double low, double high, int decimals) {
                number(label, low, high, decimals, [value, key] { return value(key); },
                    [this, at, word](double v) {
                        return QStringLiteral("obj sel %1\nmod set %2 %3=%4").arg(m_object).arg(at).arg(QLatin1String(word)).arg(v);
                    });
            };
            const double k = size();
            if (kind == QLatin1String("arr")) {
                one(tr3d("Copies"), "count", "n", 1, 20, 0);
                const QString axis[3] = { tr3d("Step right"), tr3d("Step up"), tr3d("Step forward") };
                for (int a = 0; a < 3; ++a)
                    number(axis[a], -5, 5, 2, [value, a] { return value("offset", a); },
                        [this, at, value, a](double v) {
                            Vec step { value("offset", 0), value("offset", 1), value("offset", 2) };
                            step[a] = v;
                            return QStringLiteral("obj sel %1\nmod set %2 offset=%3").arg(m_object).arg(at).arg(commas(step));
                        });
            } else if (kind == QLatin1String("circle")) {
                one(tr3d("Copies"), "count", "n", 2, 32, 0);
                one(tr3d("Radius"), "radius", "radius", 0, 10, 2);
            } else if (kind == QLatin1String("sol")) {
                one(tr3d("Thickness"), "thickness", "t", -k * 0.5, k * 0.5, 3);
            } else if (kind == QLatin1String("bev")) {
                one(tr3d("Width"), "width", "w", 0.001, k * 0.3, 3);
                one(tr3d("Steps"), "segments", "segs", 1, 8, 0);
            } else if (kind == QLatin1String("sub")) {
                one(tr3d("Levels"), "levels", "levels", 0, 4, 0);
            } else if (kind == QLatin1String("screw")) {
                one(tr3d("Angle"), "angle", "angle", -1080, 1080, 0);
                one(tr3d("Height"), "height", "height", -5, 5, 2);
                one(tr3d("Steps"), "steps", "steps", 3, 64, 0);
            } else if (kind == QLatin1String("dec")) {
                one(tr3d("Keep"), "ratio", "ratio", 0.02, 1, 2);
            } else if (kind == QLatin1String("bend") || kind == QLatin1String("twist")) {
                one(tr3d("Angle"), "angle", "angle", -360, 360, 0);
            } else if (kind == QLatin1String("taper")) {
                one(tr3d("Factor"), "factor", "factor", -1, 3, 2);
            }
        }

        void sculpt()
        {
            addSection(tr3d("Sculpt"), m_tool.brush() == SpaceTool::Brush::None);
            using B = SpaceTool::Brush;
            const std::pair<B, QString> brushes[] = { { B::None, tr3d("Off") }, { B::Draw, tr3d("Build up") },
                { B::Smooth, tr3d("Smooth") }, { B::Grab, tr3d("Pull") }, { B::Inflate, tr3d("Swell") },
                { B::Pinch, tr3d("Pinch") }, { B::Flatten, tr3d("Flatten") } };
            QStringList names;
            for (const auto &[b, name] : brushes)
                names << name;
            auto *choice = addCombo(tr3d("Brush"), names, int(m_tool.brush()),
                [this](int i) { m_tool.setBrush(SpaceTool::Brush(i)); });
            onUpdate([this, choice] {
                const QSignalBlocker block(choice);
                choice->setCurrentIndex(int(m_tool.brush()));
            });
            const double k = size();
            addSlider(tr3d("Size"), 0.01, k, std::min(m_tool.brushRadius(), k), 2,
                [this](double v) { m_tool.setBrushRadius(v); }, tr3d(" m"));
            addSlider(tr3d("Strength"), 0, 100, m_tool.brushStrength() * 100, 0,
                [this](double v) { m_tool.setBrushStrength(v / 100); }, QStringLiteral("%"));
            addCheck(tr3d("Both sides alike"), m_tool.brushMirrors(), [this](bool on) { m_tool.setBrushMirrors(on); });
            buttons({ { tr3d("Add detail"), {}, tr3d("Sculpting needs many points"),
                          [this] { act(QStringLiteral("obj sel %1\nsel mode f\nsel all\nsub 1 smooth=1").arg(m_object), tr3d("Add Detail")); } } },
                1);
        }

        int m_object = 0;
    };

} // namespace

SpaceForm *shapeForm(const AppContext &ctx, SpaceTool &tool, QWidget *parent)
{
    auto *form = new ShapePage(ctx, tool, parent);
    form->addStretch();
    form->update();
    return form;
}

} // namespace wp::space
