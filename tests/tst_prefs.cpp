#include "app/ActionManager.h"
#include "app/CommandRegistry.h"
#include "app/Preferences.h"
#include "app/dialogs/HelpDialog.h"
#include "app/dialogs/SceneSettingsDialog.h"
#include "app/Theme.h"
#include "app/prefs/KeyboardView.h"
#include "app/prefs/PreferencesDialog.h"
#include "app/prefs/ShortcutsPage.h"
#include "app/shell/ToolKeys.h"
#include "app/pen/PressureCalibration.h"
#include "core/Document.h"
#include "tools/Tool.h"
#include "tools/ToolRegistry.h"

#include <QCheckBox>
#include <QFile>
#include <QImage>
#include <QPainter>
#include <QSvgRenderer>
#include <QTemporaryDir>
#include <QTest>
#include <QUndoStack>

#include <memory>

using namespace wp;

namespace {

const char *const kToolIcons[] = { "brush", "pencil", "eraser", "stroke", "text", "paint",
    "paint-unpainted", "repaint", "unpaint", "close-gap", "line", "rectangle", "ellipse",
    "polyline", "dropper", "select", "contour-editor", "smooth-editor", "perspective", "cutter",
    "transform", "drawing-pivot", "rotate-view", "hand", "zoom", "guide" };

const char *const kActionIcons[] = { "new", "open", "save", "undo", "redo", "cut", "copy",
    "paste", "delete", "duplicate", "add", "remove", "settings", "export", "import", "onion-skin",
    "light-table", "grid", "mirror", "fit", "zoom-in", "zoom-out", "rotate", "play", "pause",
    "stop", "loop", "first", "last", "prev", "next", "keyframe", "keyframe-remove", "animate",
    "layer-add", "layer-drawing", "layer-peg", "layer-group", "peg", "eye", "eye-off", "lock",
    "unlock", "palette", "swatch-add", "gradient", "protect", "clone", "library", "reference",
    "folder", "camera", "guide", "symmetry", "perspective", "ruler", "effects", "blur", "glow",
    "shadow", "tint", "curve", "ease", "linear", "constant", "expand", "collapse", "more",
    "search", "check", "close", "warning", "bitmap", "vector" };

void checkSvg(const QString &path)
{
    QVERIFY2(QFile::exists(path), qPrintable(path));
    QFile f(path);
    QVERIFY(f.open(QIODevice::ReadOnly));
    const QByteArray data = f.readAll();
    QVERIFY2(data.contains("#d0d4dc"), qPrintable(path));
    QSvgRenderer r(data);
    QVERIFY2(r.isValid(), qPrintable(path));
    QImage img(48, 48, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    QPainter p(&img);
    r.render(&p);
    p.end();
    // Something must be drawn.
    bool any = false;
    for (int y = 0; y < img.height() && !any; ++y)
        for (int x = 0; x < img.width() && !any; ++x)
            any = qAlpha(img.pixel(x, y)) > 0;
    QVERIFY2(any, qPrintable(path));
}

} // namespace

class TstPrefs : public QObject {
    Q_OBJECT

private:
    std::unique_ptr<QTemporaryDir> m_settingsDir; // Freed with the test object

private slots:
    void initTestCase()
    {
        m_settingsDir.reset(new QTemporaryDir);
        auto *dir = m_settingsDir.get();
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, dir->path());
    }

    void sharedIconsExistAndRender()
    {
        for (const char *n : kToolIcons)
            checkSvg(QStringLiteral(":/icons/tools/%1.svg").arg(QLatin1String(n)));
        for (const char *n : kActionIcons)
            checkSvg(QStringLiteral(":/icons/actions/%1.svg").arg(QLatin1String(n)));
    }

    void everyRegisteredToolHasIcon()
    {
        for (const auto &factory : ToolRegistry::factories()) {
            std::unique_ptr<Tool> t(factory());
            QVERIFY(t);
            checkSvg(QStringLiteral(":/icons/%1.svg").arg(t->iconName()));
        }
    }

    void pressureCurveMonotonic()
    {
        QCOMPARE(pressurePresetNames().size(), kPressurePresetCount);
        for (int preset = 0; preset < kPressurePresetCount; ++preset) {
            const ResponseCurve c = pressurePresetCurve(PressurePreset(preset));
            double prev = -1;
            for (int i = 0; i <= 100; ++i) {
                const double v = c.map(i / 100.0);
                QVERIFY(v >= prev - 1e-6);
                QVERIFY(v >= 0 && v <= 1);
                prev = v;
            }
            QVERIFY(qAbs(c.map(0)) < 1e-3);
            QVERIFY(qAbs(c.map(1) - 1) < 1e-3);
            QCOMPARE(pressurePresetIndex(c), preset);
        }
        // Soft maps mid pressure higher than Firm.
        QVERIFY(pressurePresetCurve(PressurePreset::Soft).map(0.5)
            > pressurePresetCurve(PressurePreset::Firm).map(0.5));
        QVERIFY(qAbs(pressurePresetCurve(PressurePreset::Linear).map(0.5) - 0.5) < 0.02);
        QCOMPARE(pressurePresetIndex(ResponseCurve({ { 0, 0 }, { 0.5, 0.9 }, { 1, 1 } })), -1);
    }

    void shortcutEditingPersistsAndConflicts()
    {
        ActionManager *am = ActionManager::instance();
        am->add(QStringLiteral("test.a"), QStringLiteral("A"), QKeySequence(QStringLiteral("Ctrl+Alt+1")),
            QStringLiteral("Test"));
        am->add(QStringLiteral("test.b"), QStringLiteral("B"), QKeySequence(QStringLiteral("Ctrl+Alt+2")),
            QStringLiteral("Test"));

        const QKeySequence two(QStringLiteral("Ctrl+Alt+2"));
        QVERIFY(!PreferencesDialog::assignShortcut(QStringLiteral("test.a"), two, false));
        QCOMPARE(am->action(QStringLiteral("test.a"))->shortcut(),
            QKeySequence(QStringLiteral("Ctrl+Alt+1")));
        QCOMPARE(am->conflict(two, QStringLiteral("test.a")), QStringLiteral("test.b"));

        QVERIFY(PreferencesDialog::assignShortcut(QStringLiteral("test.a"), two, true));
        QVERIFY(am->action(QStringLiteral("test.b"))->shortcut().isEmpty());
        QCOMPARE(am->action(QStringLiteral("test.a"))->shortcut(), two);
        QCOMPARE(Preferences::instance()->value(QStringLiteral("shortcuts/test.a")).toString(),
            two.toString());

        // Export, reset, import round trip
        QTemporaryDir dir;
        const QString file = dir.filePath(QStringLiteral("keys.json"));
        QVERIFY(PreferencesDialog::exportShortcuts(file));
        am->resetShortcut(QStringLiteral("test.a"));
        am->resetShortcut(QStringLiteral("test.b"));
        QCOMPARE(am->action(QStringLiteral("test.a"))->shortcut(),
            QKeySequence(QStringLiteral("Ctrl+Alt+1")));
        QVERIFY(PreferencesDialog::importShortcuts(file) > 0);
        QCOMPARE(am->action(QStringLiteral("test.a"))->shortcut(), two);
        QVERIFY(am->action(QStringLiteral("test.b"))->shortcut().isEmpty());
        QCOMPARE(PreferencesDialog::importShortcuts(dir.filePath(QStringLiteral("none.json"))), -1);

        am->resetAll();
        QCOMPARE(am->action(QStringLiteral("test.b"))->shortcut(),
            QKeySequence(QStringLiteral("Ctrl+Alt+2")));
    }

    void shortcutsRecordShareAndKeyboard()
    {
        ActionManager *am = ActionManager::instance();
        am->resetAll();
        am->add(QStringLiteral("tool.zz1"), QStringLiteral("Zed One"), QKeySequence(QStringLiteral("Ctrl+Alt+J")),
            QStringLiteral("Test"));
        am->add(QStringLiteral("tool.zz2"), QStringLiteral("Zed Two"), QKeySequence(), QStringLiteral("Test"));
        ShortcutsPage page;
        page.resize(700, 600);
        page.show();
        page.setFilter(QStringLiteral("zed"));
        ShortcutList *list = page.list();
        QCOMPARE(list->visibleIds().size(), 2);

        // Press a key to record it: the command gets one more key.
        list->record(QStringLiteral("tool.zz2"));
        QTest::keyClick(list, Qt::Key_K, Qt::ControlModifier | Qt::AltModifier);
        QCOMPARE(am->shortcuts(QStringLiteral("tool.zz2")).size(), 1);
        list->record(QStringLiteral("tool.zz2"));
        QTest::keyClick(list, Qt::Key_Escape);
        QVERIFY(list->recording().isEmpty());

        // A taken key asks first; tools may share it, or the new one takes over.
        page.addKey(QStringLiteral("tool.zz2"), QKeySequence(QStringLiteral("Ctrl+Alt+J")));
        QCOMPARE(page.pendingId(), QStringLiteral("tool.zz2"));
        QCOMPARE(am->shortcuts(QStringLiteral("tool.zz2")).size(), 1);
        page.share();
        QCOMPARE(am->shortcuts(QStringLiteral("tool.zz2")).size(), 2);
        QCOMPARE(am->shortcuts(QStringLiteral("tool.zz1")).size(), 1);
        am->resetShortcut(QStringLiteral("tool.zz2"));
        page.addKey(QStringLiteral("tool.zz2"), QKeySequence(QStringLiteral("Ctrl+Alt+J")));
        page.takeOver();
        QVERIFY(am->shortcuts(QStringLiteral("tool.zz1")).isEmpty());

        // Both keys survive export and import.
        am->setShortcuts(QStringLiteral("tool.zz1"),
            { QKeySequence(QStringLiteral("F9")), QKeySequence(QStringLiteral("Ctrl+F9")) });
        QTemporaryDir dir;
        const QString file = dir.filePath(QStringLiteral("k.json"));
        QVERIFY(PreferencesDialog::exportShortcuts(file));
        am->resetAll();
        QVERIFY(PreferencesDialog::importShortcuts(file) > 0);
        QCOMPARE(am->shortcuts(QStringLiteral("tool.zz1")).size(), 2);

        // The keyboard shows what is on a key with the held modifiers.
        KeyboardView keys;
        QVERIFY(keys.commandsOn(QStringLiteral("F9")).contains(QStringLiteral("tool.zz1")));
        keys.setModifiers(Qt::ControlModifier);
        QCOMPARE(keys.commandsOn(QStringLiteral("F9")), QStringList { QStringLiteral("tool.zz1") });
        keys.setModifiers(Qt::ShiftModifier);
        QVERIFY(keys.commandsOn(QStringLiteral("F9")).isEmpty());
        am->resetAll();
    }

    void toolKeyAgainAndSharedKeys()
    {
        Preferences *p = Preferences::instance();
        const auto all = [](const QString &) { return true; };
        p->setValue("input/sameKey", 0);
        QCOMPARE(toolAfterRepeat("brush", "eraser", all), QStringLiteral("brush"));
        p->setValue("input/sameKey", 1);
        QCOMPARE(toolAfterRepeat("brush", "eraser", all), QStringLiteral("eraser"));
        p->setValue("input/sameKey", 0);
        p->setValue("input/springMs", 600);
        QCOMPARE(springHoldMs(), 600);
        p->setValue("input/springMs", 350);

        ActionManager *am = ActionManager::instance();
        am->add(QStringLiteral("tool.yy1"), QStringLiteral("Y1"), QKeySequence(QStringLiteral("F10")), "Test");
        am->add(QStringLiteral("tool.yy2"), QStringLiteral("Y2"), QKeySequence(QStringLiteral("F10")), "Test");
        QCOMPARE(nextToolForKey(QKeySequence("F10"), "yy1"), QStringLiteral("yy2"));
        QCOMPARE(nextToolForKey(QKeySequence("F10"), "yy2"), QStringLiteral("yy1"));
    }

    void preferencesDialogBuilds()
    {
        PreferencesDialog dlg;
        for (int i = 0; i < PreferencesDialog::PageCount; ++i) {
            dlg.showPage(PreferencesDialog::Page(i));
            QCOMPARE(int(dlg.currentPage()), i);
        }
        dlg.show();
    }

    void settingsSearchMarksAndSwitches()
    {
        PreferencesDialog dlg;
        dlg.show();
        dlg.showPage(PreferencesDialog::General);
        dlg.search(QStringLiteral("stabil"));
        // Jumps to the page with hits and dims the others.
        QCOMPARE(dlg.currentPage(), PreferencesDialog::PenTablet);
        QVERIFY(dlg.pageHasHits(PreferencesDialog::PenTablet));
        QVERIFY(!dlg.pageHasHits(PreferencesDialog::General));
        QWidget *row = dlg.findChild<QWidget *>(QStringLiteral("setting:pen.stabilizerMode"));
        QVERIFY(row && row->property("hit").toBool());
        dlg.search(QString());
        QVERIFY(dlg.pageHasHits(PreferencesDialog::General));
        QVERIFY(!row->property("hit").toBool());

        // A toggle takes effect at once; Reset Page puts it back.
        dlg.showPage(PreferencesDialog::General);
        QWidget *overwrite = dlg.findChild<QWidget *>(QStringLiteral("setting:general.overwrite"));
        QVERIFY(overwrite);
        auto *box = overwrite->findChild<QCheckBox *>();
        QVERIFY(box);
        const bool before = Preferences::instance()->overwriteCells();
        box->setChecked(!before);
        QCOMPARE(Preferences::instance()->overwriteCells(), !before);
        box->setChecked(before);

        // The text size of the interface changes while the window is open.
        Theme::setFontSize(14);
        QCOMPARE(qApp->font().pointSize(), 14);
        Theme::setFontSize(0);
    }

    void sceneSettingsApplyUndo()
    {
        Document doc;
        const int w = doc.scene().width, h = doc.scene().height;
        const int frames = doc.scene().frameCount;
        const double fps = doc.scene().fps;

        SceneSettingsDialog dlg(&doc);
        dlg.setValues(QStringLiteral("Renamed"), 1280, 720, 30.0, 96, QColor(10, 20, 30));
        QCOMPARE(dlg.widthValue(), 1280);
        QCOMPARE(dlg.fpsValue(), 30.0);
        dlg.apply();
        QCOMPARE(doc.scene().width, 1280);
        QCOMPARE(doc.scene().height, 720);
        QCOMPARE(doc.scene().fps, 30.0);
        QCOMPARE(doc.scene().frameCount, 96);
        QCOMPARE(doc.scene().backgroundColor, QColor(10, 20, 30));
        QCOMPARE(doc.scene().name, QStringLiteral("Renamed"));

        doc.undoStack()->undo();
        QCOMPARE(doc.scene().width, w);
        QCOMPARE(doc.scene().height, h);
        QCOMPARE(doc.scene().fps, fps);
        QCOMPARE(doc.scene().frameCount, frames);
        doc.undoStack()->redo();
        QCOMPARE(doc.scene().width, 1280);
    }

    void sceneSettingsAspectLock()
    {
        Document doc;
        SceneSettingsDialog dlg(&doc);
        dlg.setValues(QStringLiteral("S"), 1920, 1080, 24.0, 48, Qt::white);
        dlg.setAspectLocked(true);
        dlg.setValues(QStringLiteral("S"), 1920, 1080, 24.0, 48, Qt::white);
        QCOMPARE(dlg.widthValue(), 1920);
        QCOMPARE(dlg.heightValue(), 1080);
    }

    void cameraCommands()
    {
        Document doc;
        const auto cmds = CommandRegistry::commands();
        auto find = [&](const QString &id) -> const CommandInfo * {
            for (const CommandInfo &c : cmds)
                if (c.id == id)
                    return &c;
            return nullptr;
        };
        const CommandInfo *key = find(QStringLiteral("scene.cameraKey"));
        const CommandInfo *reset = find(QStringLiteral("scene.resetCamera"));
        QVERIFY(key && reset);
        QVERIFY(find(QStringLiteral("scene.settings")));
        QVERIFY(find(QStringLiteral("edit.preferences")));
        QVERIFY(find(QStringLiteral("help.gettingStarted")));
        QVERIFY(find(QStringLiteral("help.shortcuts")));

        AppContext ctx;
        ctx.doc = &doc;
        doc.setCurrentFrame(5);
        key->run(ctx);
        QVERIFY(doc.scene().camera.hasKeyAt(5));
        doc.undoStack()->undo();
        QVERIFY(!doc.scene().camera.hasKeyAt(5));
        doc.undoStack()->redo();
        reset->run(ctx);
        QVERIFY(!doc.scene().camera.isAnimated());
        doc.undoStack()->undo();
        QVERIFY(doc.scene().camera.hasKeyAt(5));
    }

    void helpDialogHasContent()
    {
        HelpDialog dlg;
        const QString t = dlg.plainText();
        QVERIFY(t.contains(QStringLiteral("Getting Started")));
        QVERIFY(t.size() > 500);
        // Sections for the Clip Studio style features must not drift away.
        for (const char *h : { "Brushes panel", "Navigator", "Selection", "Layer masks and clipping" })
            QVERIFY2(t.contains(QLatin1String(h)), h);
    }
};

QTEST_MAIN(TstPrefs)
#include "tst_prefs.moc"
