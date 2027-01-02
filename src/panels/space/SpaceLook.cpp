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
            light();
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
                    script = QStringLiteral("mat + %1 color=%2 shade=%3 steps=%4 soft=%5 bias=%6 line=%7 picture=%8\n"
                                            "mat %1 %9\nobj sel %10\nsel none\nmat use %1")
                                 .arg(name, hex(colourOf(own.value(QLatin1String("color")))),
                                     shade.isNull() ? QStringLiteral("auto") : hex(colourOf(shade)))
                                 .arg(own.value(QLatin1String("steps")).toInt(2))
                                 .arg(own.value(QLatin1String("soft")).toDouble())
                                 .arg(own.value(QLatin1String("bias")).toDouble())
                                 .arg(own.value(QLatin1String("line")).toBool() ? 1 : 0)
                                 .arg(own.value(QLatin1String("picture")).toInt())
                                 .arg(settings)
                                 .arg(id);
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

        QJsonObject sun() const
        {
            for (const QJsonValue &l : all().value(QLatin1String("lights")).toArray())
                if (l.toObject().value(QLatin1String("sun")).toBool())
                    return l.toObject();
            return {};
        }

        void light()
        {
            addSection(tr3d("Sun and shadow"));
            const int id = sun().value(QLatin1String("id")).toInt();
            if (id) {
                auto *ball = new SunBall(this);
                const auto read = [this, ball] {
                    const QJsonObject s = sun();
                    const Camera &c = scene().camera();
                    ball->set(s.value(QLatin1String("az")).toDouble(), s.value(QLatin1String("el")).toDouble(),
                        c.azimuth(), c.elevation());
                };
                read();
                onUpdate([read, ball] {
                    if (QWidget::mouseGrabber() != ball)
                        read();
                });
                connect(ball, &SunBall::moved, this, [this, id](double az, double el) {
                    m_tool.preview(QStringLiteral("lt %1 az=%2 el=%3").arg(id).arg(az).arg(el), tr3d("Move the Sun"));
                });
                connect(ball, &SunBall::released, this, [this] { m_tool.commitPreview(); });
                addFullWidthWidget(ball);
                number(tr3d("Brightness"), 0, 200, 0, [this] { return sun().value(QLatin1String("strength")).toDouble() * 100; },
                    [id](double v) { return QStringLiteral("lt %1 strength=%2").arg(id).arg(v / 100); }, QStringLiteral("%"));
            }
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

SpaceForm *lookForm(const AppContext &ctx, SpaceTool &tool, QWidget *parent)
{
    auto *form = new LookPage(ctx, tool, parent);
    form->addStretch();
    form->update();
    return form;
}

} // namespace wp::space
