// The look page of the 3D panel: colours and shade, ink lines, the sun, the
// sky and the camera.

#include "panels/space/SpaceForm.h"
#include "panels/space/SunBall.h"

#include "core/Document.h"
#include "core/Palette.h"
#include "core/Scene.h"

#include <QColorDialog>
#include <QFileDialog>
#include <QImageReader>
#include <QJsonObject>

#include <cmath>

namespace wp::space {

namespace {

    // The light the controls are about: its place in the list.
    int s_light = 0;

    QString tr3d(const char *text) { return QCoreApplication::translate("wp::Space", text); }

    QString hex(const QColor &c) { return c.name(QColor::HexRgb); }
    QColor colourOf(const QJsonValue &v)
    {
        const int n = v.toInt();
        return QColor((n >> 16) & 255, (n >> 8) & 255, n & 255);
    }

    class LookPage : public SpaceForm {
    public:
        LookPage(const AppContext &ctx, SpaceTool &tool, QWidget *parent)
            : SpaceForm(ctx, tool, parent)
        {
            if (!scene().space()) {
                addNote(tr3d("Add something first."));
                return;
            }
            colours();
            lines();
            lights();
            shadows();
            camera();
        }

    private:
        QJsonObject all() const { return outline(*scene().space()); }
        QJsonObject env() const { return all().value(QLatin1String("env")).toObject(); }

        // The material that shows on the chosen object, else the first.
        QJsonObject material() const
        {
            const QJsonArray list = all().value(QLatin1String("materials")).toArray();
            const int wanted = object(*scene().space(), m_tool.chosen()).value(QLatin1String("material")).toInt();
            for (const QJsonValue &m : list)
                if (m.toObject().value(QLatin1String("id")).toInt() == wanted)
                    return m.toObject();
            return list.first().toObject();
        }

        // Changes the look of the chosen object alone, or of everything when
        // nothing is chosen. An object that shares its material gets one of its
        // own first.
        void paint(const QString &settings, const QString &text)
        {
            const QJsonArray list = all().value(QLatin1String("materials")).toArray();
            const int id = m_tool.chosen();
            QString script;
            if (!id) {
                for (const QJsonValue &m : list)
                    script += QStringLiteral("mat %1 %2\n").arg(m.toObject().value(QLatin1String("id")).toInt()).arg(settings);
            } else {
                const QJsonObject own = material();
                const int used = own.value(QLatin1String("id")).toInt();
                bool shared = false;
                for (const Item &i : scene().items())
                    shared = shared || (i.id != id && object(*scene().space(), i.id).value(QLatin1String("material")).toInt() == used);
                if (!shared) {
                    script = QStringLiteral("mat %1 %2").arg(used).arg(settings);
                } else {
                    const QString name = QStringLiteral("Look%1-%2").arg(id).arg(list.size());
                    const QJsonValue shade = own.value(QLatin1String("shade"));
                    script = QStringLiteral("mat + %1 color=%2 shade=%3 steps=%4 soft=%5 bias=%6 line=%7 picture=%8 mode=%11\n"
                                            "mat %1 %9\nobj sel %10\nsel none\nmat use %1")
                                 .arg(name, hex(colourOf(own.value(QLatin1String("color")))),
                                     shade.isNull() ? QStringLiteral("auto") : hex(colourOf(shade)))
                                 .arg(own.value(QLatin1String("steps")).toInt(2))
                                 .arg(own.value(QLatin1String("soft")).toDouble())
                                 .arg(own.value(QLatin1String("bias")).toDouble())
                                 .arg(own.value(QLatin1String("line")).toBool() ? 1 : 0)
                                 .arg(own.value(QLatin1String("picture")).toInt())
                                 .arg(settings)
                                 .arg(id)
                                 .arg(own.value(QLatin1String("mode")).toString(QStringLiteral("toon")).toLower());
                }
            }
            act(script, text);
        }

        void colour(const QString &label, const std::function<QColor()> &read, const std::function<void(const QColor &)> &write)
        {
            QWidget *chip = addColor(label, read(), write);
            onUpdate([chip, read] {
                chip->setProperty("color", read());
                chip->update();
            });
        }

        void colours()
        {
            addSection(m_tool.chosen() ? tr3d("Colour of this object") : tr3d("Colour of everything"));
            const auto base = [this] { return colourOf(material().value(QLatin1String("color"))); };
            const auto shade = [this] {
                const QJsonValue v = material().value(QLatin1String("shade"));
                return v.isNull() ? colourOf(material().value(QLatin1String("color"))).darker(140) : colourOf(v);
            };
            colour(tr3d("Colour"), base, [this](const QColor &c) { paint("color=" + hex(c), tr3d("Object Colour")); });
            colour(tr3d("Shade colour"), shade, [this](const QColor &c) { paint("shade=" + hex(c), tr3d("Shade Colour")); });
            const auto drawing = [this] { return document().scene().palettes.colorOf(document().currentColor()); };
            buttons({ { tr3d("Use my colour"), {}, tr3d("The drawing colour, for the light side"),
                          [this, drawing] { paint("color=" + hex(drawing()) + " shade=auto", tr3d("Object Colour")); } },
                { tr3d("As my shade"), {}, tr3d("The drawing colour, for the shaded side"),
                    [this, drawing] { paint("shade=" + hex(drawing()), tr3d("Shade Colour")); } } });
            const auto steps = [this] {
                const QJsonObject m = material();
                return m.value(QLatin1String("mode")).toString() == QLatin1String("Flat") ? 0
                    : std::clamp(m.value(QLatin1String("steps")).toInt(2), 1, 4) - 1;
            };
            auto *pills = addButtonRow(tr3d("Tones"), { tr3d("Flat"), tr3d("Two"), tr3d("Three"), tr3d("Four") },
                steps(), [this](int i) {
                    paint(i == 0 ? QStringLiteral("mode=flat") : QStringLiteral("mode=toon steps=%1").arg(i + 1), tr3d("Shade Steps"));
                });
            onUpdate([pills, steps] { pills->setCurrent(steps()); });
            const auto kind = [this] {
                const QString mode = material().value(QLatin1String("mode")).toString();
                return mode == QLatin1String("Metal") ? 1 : mode == QLatin1String("Glass") ? 2 : 0;
            };
            auto *made = addButtonRow(tr3d("Made of"), { tr3d("Paint"), tr3d("Metal"), tr3d("Glass") }, kind(),
                [this](int i) {
                    paint(i == 1 ? QStringLiteral("mode=metal")
                                 : i == 2 ? QStringLiteral("mode=glass") : QStringLiteral("mode=toon"),
                        tr3d("Material"));
                });
            onUpdate([made, kind] { made->setCurrent(kind()); });
            const auto value = [this](const char *key) { return material().value(QLatin1String(key)).toDouble(); };
            materialNumber(tr3d("Amount of shade"), -100, 100, "bias", value);
            materialNumber(tr3d("Soft edge"), 0, 100, "soft", value);
            if (const Item *item = scene().item(m_tool.chosen()); item && item->mesh && !item->figure)
                buttons({ { tr3d("Picture..."), {}, tr3d("A picture wrapped round the object"), [this] { picture(); } },
                    { tr3d("No picture"), {}, {}, [this] { paint(QStringLiteral("picture=0"), tr3d("Remove Picture")); } } });
        }

        void materialNumber(const QString &label, double low, double high, const char *key,
            const std::function<double(const char *)> &value)
        {
            // Applied when let go: it may need a material of its own first.
            SliderSpin *s = addSlider(label, low, high, value(key) * 100, 0, [](double) {}, QStringLiteral("%"));
            connect(s, &kit::SliderBar::editingFinished, this, [this, s, key, label] {
                paint(QStringLiteral("%1=%2").arg(QLatin1String(key)).arg(s->value() / 100), label);
            });
            onUpdate([s, key, value] { s->setValue(value(key) * 100); });
        }

        void picture()
        {
            const QString path = QFileDialog::getOpenFileName(this, tr3d("Picture for the Object"), {},
                tr3d("Pictures (*.png *.jpg *.jpeg *.bmp *.webp)"));
            if (path.isEmpty())
                return;
            QImageReader reader(path);
            reader.setAutoTransform(true);
            if (const QSize s = reader.size(); std::max(s.width(), s.height()) > 2048)
                reader.setScaledSize(s.scaled(2048, 2048, Qt::KeepAspectRatio));
            const QImage image = reader.read();
            const Layer *l = document().scene().findLayer(m_tool.layer());
            if (image.isNull() || !isSpaceLayer(l)) {
                say(tr3d("The picture could not be read."));
                return;
            }
            auto next = posed(*l, document().currentFrame())->clone();
            QString error;
            const int id = next->setPicture(0, image, &error);
            if (!id) {
                say(error);
                return;
            }
            commit(document(), m_tool.layer(), std::move(next), tr3d("Picture Texture"));
            const int chosen = m_tool.chosen();
            // Unwrapped, so that the picture has somewhere to go.
            act(QStringLiteral("obj sel %1\nsel all\nuv box").arg(chosen), tr3d("Unwrap"));
            paint(QStringLiteral("picture=%1 color=#ffffff").arg(id), tr3d("Picture Texture"));
        }

        QJsonObject line() const { return env().value(QLatin1String("line")).toObject(); }

        void lines()
        {
            addSection(tr3d("Ink lines"));
            const auto on = [this](const char *key) {
                return [this, key] { return line().value(QLatin1String(key)).toBool(); };
            };
            const auto set = [](const char *key) {
                return [key](bool v) { return QStringLiteral("line %1=%2").arg(QLatin1String(key)).arg(v ? 1 : 0); };
            };
            flag(tr3d("Lines"), on("on"), set("on"));
            flag(tr3d("Hidden edges, dashed"), on("hidden"), set("hidden"),
                tr3d("As in a technical drawing: what is behind shows as broken lines"));
            number(tr3d("Width"), 0.5, 12, 1, [this] { return line().value(QLatin1String("width")).toDouble(); },
                [](double v) { return QStringLiteral("line width=%1").arg(v); }, tr3d(" px"));
            colour(tr3d("Line colour"), [this] { return colourOf(line().value(QLatin1String("color"))); },
                [this](const QColor &c) { act("line color=" + hex(c), tr3d("Line Colour")); });
            addSection(tr3d("Which lines"), true);
            flag(tr3d("Outlines"), on("silhouette"), set("silhouette"));
            flag(tr3d("Sharp folds"), on("creases"), set("creases"));
            flag(tr3d("Open edges"), on("border"), set("border"));
            flag(tr3d("Where objects cross"), on("intersect"), set("intersect"));
            flag(tr3d("Where colours meet"), on("material"), set("material"));
            number(tr3d("Fold angle"), 5, 120, 0, [this] { return line().value(QLatin1String("crease")).toDouble(); },
                [](double v) { return QStringLiteral("line angle=%1").arg(v); }, QStringLiteral("°"));
            number(tr3d("Thinner far off"), 0, 100, 0, [this] { return line().value(QLatin1String("thin")).toDouble() * 100; },
                [](double v) { return QStringLiteral("line thin=%1").arg(v / 100); }, QStringLiteral("%"));
            number(tr3d("Unsteady hand"), 0, 8, 1, [this] { return line().value(QLatin1String("jitter")).toDouble(); },
                [](double v) { return QStringLiteral("line jitter=%1").arg(v); });
        }

        QJsonArray lightList() const { return all().value(QLatin1String("lights")).toArray(); }
        QJsonObject chosenLight() const
        {
            const QJsonArray list = lightList();
            return list.isEmpty() ? QJsonObject()
                                  : list.at(std::clamp(s_light, 0, int(list.size()) - 1)).toObject();
        }
        double lightValue(const char *key) const { return chosenLight().value(QLatin1String(key)).toDouble(); }

        void addLight(const char *kind)
        {
            s_light = int(lightList().size());
            act(QStringLiteral("lt + %1").arg(QLatin1String(kind)), tr3d("Add Light"));
        }

        void lightNumber(const QString &label, double low, double high, int decimals, const char *key,
            const QString &name, int id, const QString &suffix)
        {
            number(label, low, high, decimals, [this, key] { return lightValue(key); },
                [id, name](double v) { return QStringLiteral("lt %1 %2=%3").arg(id).arg(name).arg(v); }, suffix);
        }

        void lightVector(const QString &label, const char *key, int id)
        {
            static const char *const axis[3] = { "X", "Y", "Z" };
            for (int i = 0; i < 3; ++i) {
                number(label + QLatin1Char(' ') + QLatin1String(axis[i]), -20, 20, 2,
                    [this, key, i] { return chosenLight().value(QLatin1String(key)).toArray().at(i).toDouble(); },
                    [this, key, i, id](double v) {
                        QJsonArray p = chosenLight().value(QLatin1String(key)).toArray();
                        p[i] = v;
                        return QStringLiteral("lt %1 %2=%3,%4,%5").arg(id).arg(QLatin1String(key))
                            .arg(p.at(0).toDouble()).arg(p.at(1).toDouble()).arg(p.at(2).toDouble());
                    },
                    tr3d(" m"));
            }
        }

        void lights()
        {
            addSection(tr3d("Lights"));
            buttons({ { tr3d("Add sun"), {}, {}, [this] { addLight("sun"); } },
                { tr3d("Add lamp"), {}, {}, [this] { addLight("point"); } },
                { tr3d("Add spot"), {}, {}, [this] { addLight("spot"); } },
                { tr3d("Add window light"), {}, tr3d("A lit rectangle, as the glow of a window"),
                    [this] { addLight("window"); } } });
            const QJsonArray list = lightList();
            if (list.isEmpty())
                return;
            s_light = std::clamp(s_light, 0, int(list.size()) - 1);
            QStringList names;
            for (int i = 0; i < list.size(); ++i)
                names << QStringLiteral("%1. %2").arg(i + 1).arg(list.at(i).toObject().value(QLatin1String("name")).toString());
            addCombo(tr3d("Light"), names, s_light, [this](int i) {
                s_light = i;
                emit m_tool.sceneShownChanged();
            });
            const QJsonObject l = chosenLight();
            const int id = l.value(QLatin1String("id")).toInt();
            const bool sun = l.value(QLatin1String("sun")).toBool();
            const bool window = l.value(QLatin1String("window")).toArray().at(0).toDouble() > 0;
            const bool spot = l.value(QLatin1String("cone")).toDouble() > 0;
            if (sun || window) {
                auto *ball = new SunBall(this);
                const auto read = [this, ball] {
                    const Camera &c = scene().camera();
                    ball->set(lightValue("az"), lightValue("el"), c.azimuth(), c.elevation());
                };
                read();
                onUpdate([read, ball] {
                    if (QWidget::mouseGrabber() != ball)
                        read();
                });
                connect(ball, &SunBall::moved, this, [this, id](double az, double el) {
                    m_tool.preview(QStringLiteral("lt %1 az=%2 el=%3").arg(id).arg(az).arg(el), tr3d("Turn the Light"));
                });
                connect(ball, &SunBall::released, this, [this] { m_tool.commitPreview(); });
                addFullWidthWidget(ball);
            }
            colour(tr3d("Light colour"), [this] { return colourOf(chosenLight().value(QLatin1String("color"))); },
                [this, id](const QColor &c) { act(QStringLiteral("lt %1 color=%2").arg(id).arg(hex(c)), tr3d("Light Colour")); });
            number(tr3d("Brightness"), 0, 300, 0, [this] { return lightValue("strength") * 100; },
                [id](double v) { return QStringLiteral("lt %1 strength=%2").arg(id).arg(v / 100); }, QStringLiteral("%"));
            colour(tr3d("Dark side colour"), [this] {
                const QJsonValue v = chosenLight().value(QLatin1String("dark"));
                return v.isNull() ? QColor(Qt::gray) : colourOf(v);
            }, [this, id](const QColor &c) { act(QStringLiteral("lt %1 dark=%2").arg(id).arg(hex(c)), tr3d("Dark Side Colour")); });
            if (!sun) {
                lightNumber(tr3d("Reach"), 0.5, 40, 1, "range", QStringLiteral("range"), id, tr3d(" m"));
                if (spot)
                    lightNumber(tr3d("Cone"), 5, 170, 0, "cone", QStringLiteral("cone"), id, QStringLiteral("°"));
                if (window)
                    for (int i = 0; i < 2; ++i)
                        number(i ? tr3d("Window height") : tr3d("Window width"), 0.2, 10, 2,
                            [this, i] { return chosenLight().value(QLatin1String("window")).toArray().at(i).toDouble(); },
                            [id, i](double v) {
                                return QStringLiteral("lt %1 %2=%3").arg(id).arg(i ? QStringLiteral("h") : QStringLiteral("w")).arg(v);
                            },
                            tr3d(" m"));
                lightVector(tr3d("Place"), "pos", id);
                if (spot)
                    lightVector(tr3d("Aim"), "aim", id);
                buttons({ { tr3d("Only this object"), {}, tr3d("The light reaches the chosen object alone"),
                              [this, id] {
                                  if (const int o = m_tool.chosen())
                                      act(QStringLiteral("lt %1 only=%2").arg(id).arg(o), tr3d("Light One Object"));
                                  else
                                      say(tr3d("Choose an object first."));
                              } },
                    { tr3d("Everything"), {}, {}, [this, id] { act(QStringLiteral("lt %1 only=all").arg(id), tr3d("Light Everything")); } } });
            }
            buttons({ { tr3d("Remove light"), {}, {}, [this, id] { act(QStringLiteral("lt - %1").arg(id), tr3d("Remove Light")); } } }, 1);
            addSection(tr3d("Rim light"), true);
            number(tr3d("Strength"), 0, 100, 0, [this] { return env().value(QLatin1String("rim")).toDouble() * 100; },
                [](double v) { return QStringLiteral("env rim=%1").arg(v / 100); }, QStringLiteral("%"));
            number(tr3d("Width"), 2, 90, 0, [this] { return env().value(QLatin1String("rim_width")).toDouble() * 100; },
                [](double v) { return QStringLiteral("env rim_width=%1").arg(v / 100); }, QStringLiteral("%"));
            colour(tr3d("Colour"), [this] { return colourOf(env().value(QLatin1String("rim_color"))); },
                [this](const QColor &c) { act("env rim_color=" + hex(c), tr3d("Rim Colour")); });
        }

        void shadows()
        {
            addSection(tr3d("Shadow and sky light"));
            const auto on = [this](const char *key) {
                return [this, key] { return env().value(QLatin1String(key)).toBool(); };
            };
            flag(tr3d("Cast shadows"), on("shadow"), [](bool v) { return QStringLiteral("env shadow=%1").arg(v ? 1 : 0); });
            flag(tr3d("Shadow on the floor"), on("ground_shadow"),
                [](bool v) { return QStringLiteral("env ground=%1").arg(v ? 1 : 0); },
                tr3d("Only the shadow is drawn: the floor itself stays clear"));
            const auto percent = [this](const char *key) { return env().value(QLatin1String(key)).toDouble() * 100; };
            number(tr3d("Shadow strength"), 0, 100, 0, [percent] { return percent("shadow_strength"); },
                [](double v) { return QStringLiteral("env strength=%1").arg(v / 100); }, QStringLiteral("%"));
            number(tr3d("Soft shadow"), 0, 100, 0, [percent] { return percent("shadow_soft"); },
                [](double v) { return QStringLiteral("env soft=%1").arg(v / 100); }, QStringLiteral("%"));
            number(tr3d("Light from all round"), 0, 100, 0, [percent] { return percent("ambient"); },
                [](double v) { return QStringLiteral("env ambient=%1").arg(v / 100); }, QStringLiteral("%"));
            addSection(tr3d("Sky"), true);
            flag(tr3d("Sky behind"), on("sky"), [](bool v) { return QStringLiteral("env sky=%1").arg(v ? 1 : 0); });
            colour(tr3d("Above"), [this] { return colourOf(env().value(QLatin1String("sky_top"))); },
                [this](const QColor &c) { act("env sky=1 top=" + hex(c), tr3d("Sky Colour")); });
            colour(tr3d("At the horizon"), [this] { return colourOf(env().value(QLatin1String("sky_low"))); },
                [this](const QColor &c) { act("env sky=1 low=" + hex(c), tr3d("Sky Colour")); });
        }

        void camera()
        {
            addSection(tr3d("Camera"), true);
            buttons({ { tr3d("Match my drawing..."), "space/guides",
                          tr3d("Draw lines over a drawn background and the camera agrees with it"),
                          [this] { m_tool.startMatch(); } } },
                1);
            const auto cam = [this] { return all().value(QLatin1String("camera")).toObject(); };
            // The same things stay the same size while the lens changes.
            number(tr3d("Lens"), 15, 200, 0, [cam] { return cam().value(QLatin1String("lens")).toDouble(); },
                [this, cam](double v) {
                    const double was = cam().value(QLatin1String("lens")).toDouble(45);
                    const Vec eye = vecOf(cam().value(QLatin1String("eye"))), at = vecOf(cam().value(QLatin1String("target")));
                    return QStringLiteral("cam lens=%1 eye=%2").arg(v).arg(commas(at + (eye - at) * (v / was)));
                },
                tr3d(" mm"));
            flag(tr3d("Keep upright lines upright"), [cam] { return cam().value(QLatin1String("upright")).toBool(); },
                [](bool v) { return QStringLiteral("cam upright=%1").arg(v ? 1 : 0); });
            flag(tr3d("No perspective"), [cam] { return cam().value(QLatin1String("ortho")).toDouble() > 0; },
                [cam](bool v) {
                    const Vec eye = vecOf(cam().value(QLatin1String("eye"))), at = vecOf(cam().value(QLatin1String("target")));
                    const double high = 24.0 / cam().value(QLatin1String("lens")).toDouble(45) * length(eye - at);
                    return QStringLiteral("cam ortho=%1").arg(v ? high : 0.0);
                });
            number(tr3d("Tilt the picture"), -45, 45, 0, [cam] { return cam().value(QLatin1String("roll")).toDouble(); },
                [](double v) { return QStringLiteral("cam roll=%1").arg(v); }, QStringLiteral("°"));
        }
    };

} // namespace

QString lookSignature(const SceneView &scene)
{
    QString out = QString::number(s_light);
    if (scene.space())
        for (const QJsonValue &v : outline(*scene.space()).value(QLatin1String("lights")).toArray()) {
            const QJsonObject l = v.toObject();
            out += QStringLiteral(",%1%2").arg(l.value(QLatin1String("id")).toInt()).arg(l.value(QLatin1String("name")).toString());
        }
    return out;
}

SpaceForm *lookForm(const AppContext &ctx, SpaceTool &tool, QWidget *parent)
{
    auto *form = new LookPage(ctx, tool, parent);
    form->addStretch();
    form->update();
    return form;
}

} // namespace wp::space
