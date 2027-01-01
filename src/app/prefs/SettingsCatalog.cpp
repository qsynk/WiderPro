#include "app/prefs/SettingsCatalog.h"

#include "app/Preferences.h"
#include "app/Theme.h"
#include "app/pen/HandSide.h"
#include "app/pen/PenButtons.h"
#include "app/pen/PenPressureDialog.h"
#include "app/pen/PressureCalibration.h"
#include "app/pen/TabletDriver.h"
#include "app/prefs/PreferencesDialog.h"
#include "widgets/ResponseCurveEditor.h"
#include "widgets/kit/Kit.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QKeySequenceEdit>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPushButton>
#include <QSignalBlocker>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace wp {

namespace {

    QString text(const char *s)
    {
        return QCoreApplication::translate("wp::PreferencesDialog", s);
    }
#define WP_T(s) text(QT_TRANSLATE_NOOP("wp::PreferencesDialog", s))

    const int kAutosaveValues[] = { 0, 1, 2, 5, 10, 15 };
    const double kScaleValues[] = { 0.75, 0.9, 1.0, 1.1, 1.25, 1.5, 1.75, 2.0 };
    constexpr int kScaleCount = int(sizeof(kScaleValues) / sizeof(kScaleValues[0]));

    Preferences *prefs() { return Preferences::instance(); }

    // Every hue of the accent colour; a click or drag picks one.
    class HueStrip : public QWidget {
    public:
        explicit HueStrip(QWidget *parent)
            : QWidget(parent)
        {
            setObjectName(QStringLiteral("accentHue"));
            setFixedHeight(kit::rowHeight());
            setCursor(Qt::PointingHandCursor);
        }

    protected:
        void paintEvent(QPaintEvent *) override
        {
            QPainter p(this);
            p.setRenderHint(QPainter::Antialiasing);
            const QRectF bar = QRectF(rect()).adjusted(kit::px(8), kit::px(7), -kit::px(8), -kit::px(7));
            QLinearGradient g(bar.topLeft(), bar.topRight());
            for (int i = 0; i <= 12; ++i)
                g.setColorAt(i / 12.0, Theme::accentForHue(i * 30 % 360));
            p.setPen(Qt::NoPen);
            p.setBrush(g);
            p.drawRoundedRect(bar, bar.height() / 2, bar.height() / 2);
            const int hue = Theme::accentHue();
            if (hue >= 0) {
                p.setBrush(Theme::accentForHue(hue));
                p.setPen(QPen(Theme::colors().text, 2));
                p.drawEllipse(QPointF(bar.left() + bar.width() * hue / 359.0, bar.center().y()),
                    kit::px(7), kit::px(7));
            }
        }
        void mousePressEvent(QMouseEvent *e) override { pick(e->position().x()); }
        void mouseMoveEvent(QMouseEvent *e) override { pick(e->position().x()); }

    private:
        void pick(double x)
        {
            const double t = std::clamp((x - kit::px(8)) / std::max(1.0, width() - 2.0 * kit::px(8)), 0.0, 1.0);
            const int hue = int(std::lround(t * 359));
            if (hue != Theme::accentHue())
                Theme::setAccentHue(hue);
            update();
        }
    };

    QWidget *accentWidget(QWidget *parent)
    {
        auto *host = new QWidget(parent);
        auto *h = new QHBoxLayout(host);
        h->setContentsMargins(kit::px(8), 0, 0, 0);
        h->addWidget(new QLabel(WP_T("Accent colour"), host));
        auto *strip = new HueStrip(host);
        h->addWidget(strip, 1);
        auto *reset = new QPushButton(WP_T("Theme's own"), host);
        QObject::connect(reset, &QPushButton::clicked, strip, [strip]() {
            Theme::setAccentHue(-1);
            strip->update();
        });
        h->addWidget(reset);
        return host;
    }

    QWidget *flipKeyWidget(QWidget *parent)
    {
        auto *host = new QWidget(parent);
        auto *h = new QHBoxLayout(host);
        h->setContentsMargins(kit::px(8), 0, 0, 0);
        h->addWidget(new QLabel(WP_T("Hold to flip drawings"), host), 1);
        auto *key = new QKeySequenceEdit(QKeySequence(prefs()->flipHoldKey()), host);
        key->setMaximumSequenceLength(1);
        key->setClearButtonEnabled(true);
        key->setMaximumWidth(kit::px(150));
        QObject::connect(key, &QKeySequenceEdit::keySequenceChanged, key, [](const QKeySequence &seq) {
            prefs()->setFlipHoldKey(seq.toString(QKeySequence::PortableText));
        });
        h->addWidget(key);
        return host;
    }

    QWidget *libraryWidget(QWidget *parent)
    {
        auto *row = new QWidget(parent);
        auto *rl = new QHBoxLayout(row);
        rl->setContentsMargins(kit::px(8), 0, 0, 0);
        rl->addWidget(new QLabel(WP_T("Library folder"), row));
        auto *path = new QLineEdit(prefs()->libraryFolder(), row);
        path->setReadOnly(true);
        auto *browse = new QPushButton(WP_T("Browse..."), row);
        rl->addWidget(path, 1);
        rl->addWidget(browse);
        QObject::connect(browse, &QPushButton::clicked, path, [path]() {
            const QString dir = QFileDialog::getExistingDirectory(path->window(), WP_T("Library Folder"), path->text());
            if (dir.isEmpty())
                return;
            path->setText(dir);
            prefs()->setLibraryFolder(dir);
        });
        return row;
    }

    QWidget *pressureWidget(QWidget *parent)
    {
        auto *host = new QWidget(parent);
        auto *both = new QHBoxLayout(host);
        both->setContentsMargins(kit::px(8), 0, 0, 0);
        // A read-only picture of the curve; the dialog edits it.
        auto *preview = new ResponseCurveEditor(host);
        preview->setCurve(prefs()->pressureCurve());
        preview->setEnabled(false);
        preview->setMinimumSize(180, 150);
        preview->setMaximumWidth(240);
        auto *name = new QLabel(host);
        auto refresh = [preview, name]() {
            const ResponseCurve c = prefs()->pressureCurve();
            preview->setCurve(c);
            name->setText(WP_T("Current curve: %1").arg(pressureCurveName(c)));
        };
        refresh();
        auto *open = new QPushButton(WP_T("Pen Pressure Settings..."), host);
        QObject::connect(open, &QPushButton::clicked, host, [host, refresh]() {
            PenPressureDialog::run(host->window());
            refresh();
        });
        auto *side = new QVBoxLayout;
        side->addWidget(name);
        side->addWidget(open, 0, Qt::AlignLeft);
        side->addStretch();
        both->addWidget(preview);
        both->addSpacing(8);
        both->addLayout(side, 1);
        return host;
    }

    QWidget *ffmpegWidget(QWidget *parent)
    {
        auto *host = new QWidget(parent);
        auto *v = new QVBoxLayout(host);
        v->setContentsMargins(kit::px(8), 0, 0, 0);
        auto *rl = new QHBoxLayout;
        auto *path = new QLineEdit(prefs()->value(QStringLiteral("export/ffmpegPath")).toString(), host);
        path->setPlaceholderText(WP_T("Path to ffmpeg"));
        auto *browse = new QPushButton(WP_T("Browse..."), host);
        auto *detect = new QPushButton(WP_T("Detect"), host);
        rl->addWidget(path, 1);
        rl->addWidget(browse);
        rl->addWidget(detect);
        v->addLayout(rl);
        auto *status = new QLabel(host);
        status->setWordWrap(true);
        status->setProperty("dim", true);
        v->addWidget(status);
        auto refresh = [path, status]() {
            const QString t = path->text().trimmed();
            if (t.isEmpty())
                status->setText(WP_T("Not set. MP4, MOV and WebM export need FFmpeg."));
            else if (QFileInfo(t).isFile())
                status->setText(WP_T("FFmpeg found."));
            else
                status->setText(WP_T("File not found."));
        };
        QObject::connect(path, &QLineEdit::textChanged, path, [refresh](const QString &t) {
            prefs()->setValue(QStringLiteral("export/ffmpegPath"), t.trimmed());
            refresh();
        });
        QObject::connect(browse, &QPushButton::clicked, path, [path]() {
            const QString file = QFileDialog::getOpenFileName(path->window(), WP_T("Select FFmpeg"),
                path->text().isEmpty() ? QDir::homePath() : QFileInfo(path->text()).absolutePath());
            if (!file.isEmpty())
                path->setText(file);
        });
        QObject::connect(detect, &QPushButton::clicked, path, [path, status]() {
            const QString found = PreferencesDialog::detectFfmpeg();
            if (found.isEmpty())
                status->setText(WP_T("FFmpeg was not found on this computer."));
            else
                path->setText(found);
        });
        refresh();
        return host;
    }

} // namespace

QVector<Setting> settingsCatalog()
{
    using D = PreferencesDialog;
    QVector<Setting> out;
    int page = D::General;
    QString section;
    auto base = [&](const char *id, Setting::Type type, const QString &label, const QString &hint,
                    const QString &keywords) {
        Setting s;
        s.id = QString::fromLatin1(id);
        s.page = page;
        s.section = section;
        s.label = label;
        s.hint = hint;
        s.keywords = keywords;
        s.type = type;
        return s;
    };
    auto toggle = [&](const char *id, const QString &label, bool def, std::function<bool()> get,
                      std::function<void(bool)> set, const QString &hint = {}, const QString &keywords = {}) {
        Setting s = base(id, Setting::Type::Toggle, label, hint, keywords);
        s.def = def;
        s.get = [get]() { return QVariant(get()); };
        s.set = [set](const QVariant &v) { set(v.toBool()); };
        out << s;
    };
    auto choice = [&](const char *id, const QString &label, const QStringList &items, int def,
                      std::function<int()> get, std::function<void(int)> set, const QString &hint = {},
                      const QString &keywords = {}) {
        Setting s = base(id, Setting::Type::Choice, label, hint, keywords);
        s.choices = items;
        s.def = def;
        s.get = [get]() { return QVariant(get()); };
        s.set = [set](const QVariant &v) { set(v.toInt()); };
        out << s;
    };
    auto slider = [&](const char *id, const QString &label, double min, double max, int decimals,
                      const QString &suffix, double def, std::function<double()> get,
                      std::function<void(double)> set, const QString &hint = {}, const QString &keywords = {}) {
        Setting s = base(id, Setting::Type::Slider, label, hint, keywords);
        s.min = min;
        s.max = max;
        s.decimals = decimals;
        s.suffix = suffix;
        s.def = def;
        s.get = [get]() { return QVariant(get()); };
        s.set = [set](const QVariant &v) { set(v.toDouble()); };
        out << s;
    };
    auto widget = [&](const char *id, const QString &label, std::function<QWidget *(QWidget *)> make,
                      const QString &hint = {}, const QString &keywords = {}) {
        Setting s = base(id, Setting::Type::Widget, label, hint, keywords);
        s.make = std::move(make);
        out << s;
    };
    auto colour = [&](const char *id, const QString &label, const QColor &def, std::function<QColor()> get,
                      std::function<void(const QColor &)> set) {
        Setting s = base(id, Setting::Type::Colour, label, {}, {});
        s.def = def;
        s.get = [get]() { return QVariant(get()); };
        s.set = [set](const QVariant &v) { set(v.value<QColor>()); };
        out << s;
    };

    // ---- General
    section = WP_T("Appearance");
    const QStringList themes = Theme::available();
    QStringList themeNames;
    for (const QString &t : themes)
        themeNames << Theme::displayName(t);
    choice("general.theme", WP_T("Theme"), themeNames, 0,
        [themes]() { return std::max(0, int(themes.indexOf(prefs()->theme()))); },
        [themes](int i) {
            const QString t = themes.value(i, themes.first());
            prefs()->setTheme(t);
            Theme::apply(t);
        },
        {}, WP_T("dark light midnight colour"));
    widget("general.accent", WP_T("Accent colour"), accentWidget, {}, WP_T("hue theme color"));
    QStringList scales;
    for (double s : kScaleValues)
        scales << QStringLiteral("%1%").arg(int(std::lround(s * 100)));
    choice("general.scale", WP_T("Interface scale"), scales, 2,
        []() {
            int best = 2;
            for (int i = 0; i < kScaleCount; ++i)
                if (std::abs(kScaleValues[i] - prefs()->uiScale()) < 0.01)
                    best = i;
            return best;
        },
        [](int i) { prefs()->setUiScale(kScaleValues[std::clamp(i, 0, kScaleCount - 1)]); },
        WP_T("Buttons, rows and icons."), WP_T("size zoom ui icons big small"));
    QStringList sizes { WP_T("System") };
    for (int pt = 8; pt <= 16; ++pt)
        sizes << WP_T("%1 pt").arg(pt);
    choice("general.fontSize", WP_T("Text size"), sizes, 0,
        []() { return Theme::fontSize() == 0 ? 0 : std::clamp(Theme::fontSize() - 7, 1, 9); },
        [](int i) { Theme::setFontSize(i <= 0 ? 0 : i + 7); }, {}, WP_T("font"));
    toggle("general.touch", WP_T("Larger controls for pen and finger"), false,
        []() { return kit::touch(); }, [](bool on) { kit::setTouch(on); }, {}, WP_T("tablet touch"));
    toggle("general.animate", WP_T("Animate the interface"), true, []() { return kit::animated(); },
        [](bool on) { kit::setAnimated(on); });
    toggle("general.tips", WP_T("Pictures in tooltips"), true,
        []() { return prefs()->value("interface/tipPictures", true).toBool(); },
        [](bool on) { prefs()->setValue("interface/tipPictures", on); },
        WP_T("A small drawing where words are not enough."), WP_T("help hover"));

    section = WP_T("Start");
    choice("general.atStart", WP_T("When WiderPro starts"),
        { WP_T("Start screen"), WP_T("Blank scene"), WP_T("Last file") }, 0,
        []() { return int(atStart()); }, [](int i) { setAtStart(AtStart(i)); }, {},
        WP_T("welcome launch open recent splash"));

    section = WP_T("Editing");
    QStringList saves { WP_T("Off") };
    saves << WP_T("Every minute") << WP_T("Every 2 minutes") << WP_T("Every 5 minutes")
          << WP_T("Every 10 minutes") << WP_T("Every 15 minutes");
    choice("general.autosave", WP_T("Autosave"), saves, 3,
        []() {
            for (int i = 0; i < 6; ++i)
                if (kAutosaveValues[i] == prefs()->autosaveMinutes())
                    return i;
            return 3;
        },
        [](int i) { prefs()->setAutosaveMinutes(kAutosaveValues[std::clamp(i, 0, 5)]); }, {},
        WP_T("backup save"));
    slider("general.undo", WP_T("Undo steps"), 10, 5000, 0, {}, 500,
        []() { return double(prefs()->undoLimit()); },
        [](double v) { prefs()->setUndoLimit(int(std::lround(v))); },
        WP_T("Applies to the next scene you open."), WP_T("history limit"));
    toggle("general.overwrite", WP_T("New drawings overwrite the following cells"), true,
        []() { return prefs()->overwriteCells(); }, [](bool on) { prefs()->setOverwriteCells(on); },
        WP_T("Off: later cells move down instead."), WP_T("timeline insert exposure"));
    widget("general.flipKey", WP_T("Hold to flip drawings"), flipKeyWidget, {}, WP_T("key flip"));

    section = WP_T("Tool keys");
    choice("general.sameKey", WP_T("Same tool key again"),
        { WP_T("Nothing"), WP_T("Tool before"), WP_T("Next of family") }, 0,
        []() { return std::clamp(prefs()->value("input/sameKey", 0).toInt(), 0, 2); },
        [](int i) { prefs()->setValue("input/sameKey", i); },
        WP_T("What pressing the key of the chosen tool does."), WP_T("shortcut cycle back previous"));
    slider("general.spring", WP_T("Hold time for a moment's tool"), 150, 1500, 0, WP_T(" ms"), 350,
        []() { return double(prefs()->value("input/springMs", 350).toInt()); },
        [](double v) { prefs()->setValue("input/springMs", int(std::lround(v))); },
        WP_T("Hold a tool key longer than this and letting go returns."),
        WP_T("spring loaded temporary switch shortcut"));

    section = WP_T("Library");
    widget("general.library", WP_T("Library folder"), libraryWidget);

    // ---- Pen & tablet
    page = D::PenTablet;
    section = WP_T("Pressure curve");
    widget("pen.pressure", WP_T("Pressure curve"), pressureWidget,
        WP_T("Brushes read pen pressure after this curve."), WP_T("pen tablet soft firm calibrate"));
    section = WP_T("Stabiliser");
    choice("pen.stabilizerMode", WP_T("Default mode"),
        { WP_T("None"), WP_T("Average"), WP_T("Pull string") }, 1,
        []() { return std::clamp(prefs()->stabilizerMode(), 0, 2); },
        [](int i) { prefs()->setStabilizer(i, prefs()->stabilizerAmount()); }, {},
        WP_T("stabilizer smoothing"));
    slider("pen.stabilizerAmount", WP_T("Default amount"), 0, 1, 2, {}, 0.3,
        []() { return prefs()->stabilizerAmount(); },
        [](double a) { prefs()->setStabilizer(prefs()->stabilizerMode(), a); }, {},
        WP_T("stabilizer smoothing"));
    section = WP_T("Response");
    choice("pen.predict", WP_T("Draw ahead of the pen"), { WP_T("Off"), WP_T("8 ms"), WP_T("12 ms"), WP_T("16 ms") }, 1,
        []() {
            const int ms = prefs()->value("pen/predictMs", 8).toInt();
            return ms <= 0 ? 0 : std::clamp((ms - 4) / 4, 1, 3);
        },
        [](int i) { prefs()->setValue("pen/predictMs", i <= 0 ? 0 : 4 + 4 * i); },
        WP_T("A guess of where the line is going, shown until the pen gets there. It is never drawn into the picture."),
        WP_T("latency lag prediction delay"));
    section = WP_T("Pen buttons");
    const auto button = [&choice](const char *id, const QString &label, penbuttons::Part part, const QString &hint) {
        const auto all = penbuttons::choices(part);
        choice(id, label, penbuttons::choiceNames(part),
            int(all.indexOf(part == penbuttons::Part::Lower ? penbuttons::Action::RightClick
                        : part == penbuttons::Part::Upper   ? penbuttons::Action::Pan
                                                            : penbuttons::Action::Eraser)),
            [part]() { return int(penbuttons::choices(part).indexOf(penbuttons::action(part))); },
            [part](int i) { penbuttons::setAction(part, penbuttons::choices(part).value(i)); }, hint,
            WP_T("barrel button stylus eraser right click pan undo"));
    };
    button("pen.lowerButton", WP_T("Lower side button"), penbuttons::Part::Lower,
        WP_T("Right click, held still, opens the ring of tools."));
    button("pen.upperButton", WP_T("Upper side button"), penbuttons::Part::Upper, {});
    button("pen.eraserEnd", WP_T("Eraser end"), penbuttons::Part::EraserEnd, {});
    section = WP_T("Touch");
    choice("touch.oneFinger", WP_T("One finger"), { WP_T("Draws"), WP_T("Moves the page") }, 0,
        []() { return prefs()->value("touch/oneFinger").toString() == QLatin1String("move") ? 1 : 0; },
        [](int i) { prefs()->setValue("touch/oneFinger", i == 1 ? "move" : "draw"); }, {},
        WP_T("finger gesture screen"));
    const auto touch = [&toggle](const char *id, const char *key, bool standard, const QString &label,
                           const QString &hint = {}) {
        toggle(id, label, standard, [key, standard]() { return prefs()->value(key, standard).toBool(); },
            [key](bool on) { prefs()->setValue(key, on); }, hint, WP_T("finger gesture touch screen"));
    };
    touch("touch.navigate", "touch/navigate", true, WP_T("Two fingers move, zoom and turn the page"));
    touch("touch.tapUndo", "touch/tapUndo", true, WP_T("Tap with two fingers to undo"));
    touch("touch.tapRedo", "touch/tapRedo", true, WP_T("Tap with three fingers to redo"));
    touch("touch.hold", "touch/hold", true, WP_T("Hold a finger still to pick the colour"));
    touch("touch.swipe", "touch/swipe", true, WP_T("Swipe three fingers to copy (down) or paste (up)"));
    touch("touch.palm", "touch/palm", true, WP_T("Ignore touch while the pen is near"));
    touch("touch.pressure", "touch/pressure", false, WP_T("A flatter finger presses harder"),
        WP_T("For screens that report how much of the finger touches."));
    choice("pen.hand", WP_T("Writing hand"), { WP_T("Right"), WP_T("Left") }, 0,
        []() { return HandSide::leftHanded() ? 1 : 0; }, [](int i) { HandSide::setLeftHanded(i == 1); },
        WP_T("Menus opened with the pen or a finger show on the other side, clear of the hand."),
        WP_T("left handed menus"));
    section = WP_T("Screen tablet");
    slider("pen.offsetX", WP_T("Pen offset, sideways"), -20, 20, 1, WP_T(" px"), 0,
        []() { return prefs()->penOffset().x(); },
        [](double v) { prefs()->setPenOffset({ v, prefs()->penOffset().y() }); },
        WP_T("If the line does not appear right under the tip."), WP_T("cursor calibrate display tablet"));
    slider("pen.offsetY", WP_T("Pen offset, up and down"), -20, 20, 1, WP_T(" px"), 0,
        []() { return prefs()->penOffset().y(); },
        [](double v) { prefs()->setPenOffset({ prefs()->penOffset().x(), v }); }, {},
        WP_T("cursor calibrate display tablet"));
#ifdef Q_OS_WIN
    section = WP_T("Tablet input");
    choice("pen.wintab", WP_T("Tablet input"), { WP_T("Automatic"), WP_T("Windows Ink"), WP_T("Wintab") }, 0,
        []() {
            const QString now = tabletdriver::chosen(prefs()->settings());
            return now == QLatin1String("ink") ? 1 : now == QLatin1String("wintab") ? 2 : 0;
        },
        [](int i) {
            prefs()->setUseWintab(i == 2);
            prefs()->setValue("pen/driver", i == 1 ? "ink" : i == 2 ? "wintab" : "auto");
        },
        WP_T("Windows Ink is built into Windows. Wintab is the tablet maker's driver: use it if there is no "
             "pressure. Automatic takes Wintab when Windows sees no pen. Takes effect after a restart."));
#endif

    // ---- Scene defaults
    page = D::SceneDefaults;
    section = WP_T("New scenes");
    auto setScene = [](int w, int h, double fps, int frames) {
        prefs()->setSceneDefaults(w, h, fps, frames);
    };
    slider("scene.width", WP_T("Width"), 16, 8192, 0, WP_T(" px"), 1920,
        []() { return double(prefs()->defaultWidth()); },
        [setScene](double v) {
            setScene(int(std::lround(v)), prefs()->defaultHeight(), prefs()->defaultFps(), prefs()->defaultFrameCount());
        },
        {}, WP_T("size resolution canvas"));
    slider("scene.height", WP_T("Height"), 16, 8192, 0, WP_T(" px"), 1080,
        []() { return double(prefs()->defaultHeight()); },
        [setScene](double v) {
            setScene(prefs()->defaultWidth(), int(std::lround(v)), prefs()->defaultFps(), prefs()->defaultFrameCount());
        },
        {}, WP_T("size resolution canvas"));
    slider("scene.fps", WP_T("Frame rate"), 1, 120, 3, WP_T(" fps"), 24,
        []() { return prefs()->defaultFps(); },
        [setScene](double v) {
            setScene(prefs()->defaultWidth(), prefs()->defaultHeight(), v, prefs()->defaultFrameCount());
        });
    slider("scene.frames", WP_T("Length"), 1, 10000, 0, WP_T(" frames"), 48,
        []() { return double(prefs()->defaultFrameCount()); },
        [setScene](double v) {
            setScene(prefs()->defaultWidth(), prefs()->defaultHeight(), prefs()->defaultFps(), int(std::lround(v)));
        },
        WP_T("Used by File > New."), WP_T("duration"));

    // ---- Onion skin
    page = D::OnionSkin;
    section = WP_T("Default colours");
    colour("onion.previous", WP_T("Previous frames"), QColor(230, 60, 60),
        []() { return prefs()->onionPreviousColor(); },
        [](const QColor &c) { prefs()->setOnionColors(c, prefs()->onionNextColor()); });
    colour("onion.next", WP_T("Next frames"), QColor(40, 170, 80),
        []() { return prefs()->onionNextColor(); },
        [](const QColor &c) { prefs()->setOnionColors(prefs()->onionPreviousColor(), c); });

    // ---- Export
    page = D::Export;
    section = WP_T("Movie export");
    widget("export.ffmpeg", WP_T("FFmpeg"), ffmpegWidget, {}, WP_T("movie mp4 mov webm video"));
    return out;
}

bool wordsMatch(const QString &query, const QString &text)
{
    const QStringList words = query.simplified().split(QLatin1Char(' '), Qt::SkipEmptyParts);
    return std::all_of(words.begin(), words.end(),
        [&text](const QString &w) { return text.contains(w, Qt::CaseInsensitive); });
}

bool settingMatches(const Setting &s, const QString &query)
{
    return wordsMatch(query, s.label + QLatin1Char(' ') + s.hint + QLatin1Char(' ') + s.section
            + QLatin1Char(' ') + s.keywords);
}

} // namespace wp
