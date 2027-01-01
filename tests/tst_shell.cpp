// Universal shell: pages, command palette ranking, radial menu slots, cut
// information, quick resize maths, scene presets and the brush options bar.

#include "tools/ToolManager.h"
#include "app/CommandRegistry.h"
#include "app/ActionManager.h"
#include "app/Preferences.h"
#include <QFile>
#include <QPushButton>
#include "app/MainWindow.h"
#include "app/shell/BarWidgets.h"
#include "canvas/CanvasView.h"
#include "io/ProjectIO.h"
#include "app/shell/CanvasFrame.h"
#include "app/shell/CanvasInteraction.h"
#include "app/shell/BarCustomiser.h"
#include "app/shell/CommandPalette.h"
#include "app/shell/ToolSlots.h"
#include "widgets/kit/Tips.h"
#include "app/shell/PaletteSources.h"
#include "app/shell/CutInfoDialog.h"
#include "app/shell/PageManager.h"
#include "app/shell/PanelHost.h"

#include <QAbstractButton>
#include "app/shell/RadialMenu.h"
#include "app/shell/RailWidgets.h"
#include "app/welcome/ScenePresets.h"
#include "app/Theme.h"
#include "app/welcome/WelcomeDialog.h"
#include "core/BrushLibrary.h"
#include "core/Document.h"
#include "tools/BrushTool.h"
#include "widgets/ClipBox.h"

#include <QComboBox>
#include <QLineEdit>
#include <QStandardPaths>
#include <QTimer>
#include <QApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QMainWindow>
#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QToolButton>
#include <QUndoStack>

#include <memory>

using namespace wp;

namespace {

PaletteEntry entry(const QString &key, const QString &title, const QString &category,
    const QString &shortcut = {}, bool enabled = true)
{
    PaletteEntry e;
    e.key = key;
    e.title = title;
    e.category = category;
    e.shortcut = shortcut;
    e.enabled = enabled;
    return e;
}

QVector<PaletteEntry> sampleEntries()
{
    return {
        entry("action:file.save", "Save", "File", "Ctrl+S"),
        entry("action:file.saveAs", "Save As...", "File", "Ctrl+Shift+S"),
        entry("action:edit.undo", "Undo", "Edit", "Ctrl+Z", false),
        entry("tool:brush", "Brush", "Tools", "Alt+B"),
        entry("tool:eraser", "Eraser", "Tools", "Alt+E"),
        entry("panel:timeline", "Show Timeline", "Panels"),
        entry("page:animate", "Go to Animate page", "Pages", "Ctrl+2"),
    };
}

QStringList keysOf(const QVector<PaletteEntry> &entries, const QVector<PaletteMatch> &matches)
{
    QStringList keys;
    for (const PaletteMatch &m : matches)
        keys << entries.at(m.index).key;
    return keys;
}

} // namespace

class TestShell : public QObject {
    Q_OBJECT

private slots:
    void clipBoxNeverWidensItsColumn()
    {
        // A bar wider than the room it gets keeps its natural layout and is
        // clipped, instead of forcing the canvas column (and the docks) wider.
        auto *content = new QWidget;
        auto *h = new QHBoxLayout(content);
        for (int i = 0; i < 12; ++i)
            h->addWidget(new QLabel(QStringLiteral("Option %1").arg(i)));
        ClipBox box(content);
        box.show(); // Hidden widgets get their resize events later
        QCOMPARE(box.minimumSizeHint().width(), 0);
        QCOMPARE(box.sizeHint().width(), content->sizeHint().width());
        box.resize(120, 30);
        QCOMPARE(content->width(), content->sizeHint().width()); // Not squeezed
        box.resize(content->sizeHint().width() + 200, 30);
        QCOMPARE(content->width(), box.width()); // Fills a wider box
    }

    // --- Command palette ---------------------------------------------------
    void fuzzyScoring()
    {
        QVERIFY(paletteFuzzyScore("brs", "Brush") > 0);
        QVERIFY(paletteFuzzyScore("xyz", "Brush") < 0);
        QVERIFY(paletteFuzzyScore("", "Brush") == 0);
        // Prefix beats word start beats a scattered subsequence.
        const double prefix = paletteFuzzyScore("sa", "Save As");
        const double inner = paletteFuzzyScore("as", "Save As");
        const double scattered = paletteFuzzyScore("sv", "Save As");
        QVERIFY(prefix > inner);
        QVERIFY(inner > scattered);
        QVERIFY(paletteFuzzyScore("BRUSH", "brush") > 0); // Case-insensitive
    }

    void rankingOrdersBestFirst()
    {
        const auto entries = sampleEntries();
        auto keys = keysOf(entries, rankPaletteEntries(entries, "sav", {}));
        QVERIFY(keys.size() >= 2);
        QCOMPARE(keys.at(0), QStringLiteral("action:file.save"));
        QCOMPARE(keys.at(1), QStringLiteral("action:file.saveAs"));

        keys = keysOf(entries, rankPaletteEntries(entries, "brush", {}));
        QCOMPARE(keys.first(), QStringLiteral("tool:brush"));

        // Every word must match; category words count.
        keys = keysOf(entries, rankPaletteEntries(entries, "tools er", {}));
        QCOMPARE(keys, QStringList { "tool:eraser" });
        QVERIFY(keysOf(entries, rankPaletteEntries(entries, "zzz", {})).isEmpty());

        // Shortcuts are searchable.
        keys = keysOf(entries, rankPaletteEntries(entries, "ctrl+2", {}));
        QCOMPARE(keys.first(), QStringLiteral("page:animate"));
    }

    void rankingRecentAndDisabled()
    {
        const auto entries = sampleEntries();
        // Empty query: recent entries first, most recent first.
        const QStringList recent { "tool:eraser", "page:animate" };
        const auto keys = keysOf(entries, rankPaletteEntries(entries, "", recent));
        QCOMPARE(keys.at(0), QStringLiteral("tool:eraser"));
        QCOMPARE(keys.at(1), QStringLiteral("page:animate"));
        QCOMPARE(keys.size(), entries.size());
        // Disabled entries sink below enabled ones of the rest.
        QCOMPARE(keys.last(), QStringLiteral("action:edit.undo"));

        // A recent entry beats an equally good one.
        QVector<PaletteEntry> twins { entry("a:one", "Open Scene", "File"),
            entry("a:two", "Open Scene", "File") };
        const auto ranked = keysOf(twins, rankPaletteEntries(twins, "open", { "a:two" }));
        QCOMPARE(ranked.first(), QStringLiteral("a:two"));

        // The recent list keeps unique keys, newest first, and is capped.
        QStringList list = pushRecentKey({}, "a");
        list = pushRecentKey(list, "b");
        list = pushRecentKey(list, "a");
        QCOMPARE(list, (QStringList { "a", "b" }));
        QStringList many;
        for (int i = 0; i < 30; ++i)
            many = pushRecentKey(many, QString::number(i), 12);
        QCOMPARE(many.size(), 12);
        QCOMPARE(many.first(), QStringLiteral("29"));
    }

    void paletteWidgetFiltersAndKeepsSelection()
    {
        CommandPalette palette;
        palette.setEntries(sampleEntries(), { "tool:brush" });
        QCOMPARE(palette.listedKeys().first(), QStringLiteral("tool:brush"));
        palette.setQuery("undo");
        QCOMPARE(palette.listedKeys().first(), QStringLiteral("action:edit.undo"));
    }

    // --- Radial menu ---------------------------------------------------------
    void radialDefaultsAndGeometry()
    {
        const QStringList d = RadialSlots::defaults();
        QCOMPARE(d.size(), RadialSlots::kCount);
        QCOMPARE(d.first(), QStringLiteral("brush"));
        // Slot 0 is straight up, slots go clockwise.
        QCOMPARE(RadialSlots::slotAt(QPointF(0, -80), 30), 0);
        QCOMPARE(RadialSlots::slotAt(QPointF(80, 0), 30), 2);
        QCOMPARE(RadialSlots::slotAt(QPointF(0, 80), 30), 4);
        QCOMPARE(RadialSlots::slotAt(QPointF(-80, 0), 30), 6);
        QCOMPARE(RadialSlots::slotAt(QPointF(60, -60), 30), 1);
        QCOMPARE(RadialSlots::slotAt(QPointF(-1, -80), 30), 0); // Slightly left of up
        QCOMPARE(RadialSlots::slotAt(QPointF(5, 5), 30), -1); // Dead zone
    }

    void radialAssignmentPersists()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString file = dir.filePath("prefs.ini");
        {
            QSettings s(file, QSettings::IniFormat);
            QCOMPARE(RadialSlots::load(s), RadialSlots::defaults());
            QStringList assigned = RadialSlots::assign(RadialSlots::load(s), 3, "line");
            assigned = RadialSlots::assign(assigned, 99, "ignored");
            assigned = RadialSlots::assign(assigned, 0, "");
            RadialSlots::save(s, assigned);
            s.sync();
        }
        QSettings s(file, QSettings::IniFormat);
        const QStringList loaded = RadialSlots::load(s);
        QCOMPARE(loaded.size(), RadialSlots::kCount);
        QCOMPARE(loaded.at(3), QStringLiteral("line"));
        QCOMPARE(loaded.at(0), QStringLiteral("brush"));
        // A short or damaged list is completed from the defaults.
        s.setValue("shell/radialSlots", QStringList { "eraser", "" });
        const QStringList fixed = RadialSlots::load(s);
        QCOMPARE(fixed.size(), RadialSlots::kCount);
        QCOMPARE(fixed.at(0), QStringLiteral("eraser"));
        QCOMPARE(fixed.at(1), QStringLiteral("pencil"));
    }

    // --- Quick resize --------------------------------------------------------
    void quickResizeMaths()
    {
        using namespace quickresize;
        QCOMPARE(dragSize(10, 0), 10.0);
        QVERIFY(dragSize(10, 50) > 10);
        QVERIFY(dragSize(10, -50) < 10);
        QCOMPARE(dragSize(10, 10000), kMaxSize);
        QCOMPARE(dragSize(10, -10000), kMinSize);
        QCOMPARE(dragOpacity(0.5, 0), 0.5);
        QCOMPARE(dragOpacity(0.5, 100), 1.0);
        QCOMPARE(dragOpacity(0.5, -1000), 0.01);
        QTemporaryDir brushDir;
        BrushLibrary::instance()->setUserFolder(brushDir.path());
        BrushTool brush;
        QVERIFY(sizeOf(&brush).has_value());
        QCOMPARE(*sizeOf(&brush), brush.brushSize());
        QVERIFY(opacityOf(&brush).has_value());
        setSize(&brush, 25);
        QCOMPARE(brush.brushSize(), 25.0);
        setOpacity(&brush, 0.5);
        QCOMPARE(brush.brushOpacity(), 0.5);
        brush.flushPreset();
    }

    // --- Pages ---------------------------------------------------------------
    void pagesSaveAndRestorePanels()
    {
        QTemporaryDir dir;
        QSettings storage(dir.filePath("pages.ini"), QSettings::IniFormat);
        PanelHost host(AppContext {}, new QLabel("canvas"));
        for (const char *id : { "colourwheel", "colour", "brushes", "toolproperties", "layers",
                 "onionskin", "timesheet", "layerproperties", "camera", "effects", "timeline" }) {
            PanelInfo info;
            info.id = QString::fromLatin1(id);
            info.title = id;
            info.area = info.id == "timeline" ? Qt::BottomDockWidgetArea : Qt::RightDockWidgetArea;
            info.create = [id](const AppContext &, QWidget *parent) -> QWidget * {
                return new QLabel(QString::fromLatin1(id), parent);
            };
            host.add(info);
        }
        host.resize(1200, 800);
        host.show();
        PageManager pages(&host, &storage);
        QSignalSpy spy(&pages, &PageManager::pageChanged);

        pages.activate("draw");
        QCOMPARE(pages.currentPage(), QStringLiteral("draw"));
        QVERIFY(host.isShown("colourwheel"));
        QVERIFY(host.isOpen("toolproperties")); // Behind Brushes
        QVERIFY(host.isShown("brushes"));
        QVERIFY(host.isShown("timeline")); // Flipping drawings while drawing
        QVERIFY(!host.isOpen("timesheet"));

        pages.switchTo("timesheet");
        QVERIFY(host.isShown("timesheet"));
        QCOMPARE(host.groups(PanelHost::Area::Left).size(), 1);
        QVERIFY(!host.isOpen("timeline"));

        // The user closes a panel on the Draw page: it stays closed next time.
        pages.switchTo("draw");
        host.close("colour");
        pages.switchTo("paint");
        QVERIFY(host.isOpen("colour"));
        pages.switchTo("draw");
        QVERIFY(!host.isOpen("colour"));
        QVERIFY(host.isShown("brushes"));
        QVERIFY(pages.hasSavedLayout("draw"));

        // Reset brings back the built-in panels.
        pages.resetPage("draw");
        QVERIFY(!pages.hasSavedLayout("draw"));
        QVERIFY(host.isOpen("colour"));

        // Unknown pages are ignored; the stored current page survives.
        pages.switchTo("nonexistent");
        QCOMPARE(pages.currentPage(), QStringLiteral("draw"));
        pages.switchTo("export");
        QCOMPARE(PageManager::storedCurrentPage(storage), QStringLiteral("export"));
        QVERIFY(spy.count() >= 5);
    }

    void aColumnShrinksToIconsAndOpensPanelsAsCards()
    {
        QWidget window;
        window.resize(1000, 700);
        auto *host = new PanelHost(AppContext {}, new QLabel("canvas"), &window);
        host->resize(1000, 700);
        for (const char *id : { "one", "two" })
            host->add({ QString::fromLatin1(id), "Panel", Qt::RightDockWidgetArea, false, 0, {},
                [](const AppContext &, QWidget *parent) -> QWidget * { return new QLabel(parent); } });
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        host->open("one");
        host->open("two");
        host->setColumnCollapsed(PanelHost::Area::Right, true);
        QVERIFY(!host->isShown("two"));
        auto *button = window.findChild<QAbstractButton *>("strip.one");
        QVERIFY(button && button->isVisible());
        button->click();
        QCOMPARE(host->cardPanel(), QString("one"));
        QVERIFY(host->panel("one")->isVisible());
        button->click();
        QVERIFY(host->cardPanel().isEmpty());
        QVERIFY(host->layout().value("right").toObject().value("strip").toBool());

        window.findChild<QAbstractButton *>("stripExpand")->click();
        QTRY_VERIFY(!host->isColumnCollapsed(PanelHost::Area::Right));
        QTRY_VERIFY(host->isShown("two"));
    }

    void aClosedFloatingPanelComesBackToItsPlace()
    {
        QWidget window;
        window.resize(900, 600);
        auto *host = new PanelHost(AppContext {}, new QLabel("canvas"), &window);
        host->add({ "one", "Panel", Qt::RightDockWidgetArea, false, 0, {},
            [](const AppContext &, QWidget *parent) -> QWidget * { return new QLabel(parent); } });
        window.show();
        host->floatPanel("one", QRect(60, 70, 300, 260));
        host->close("one");
        host->open("one");
        QVERIFY(host->isFloating("one"));
        QCOMPARE(host->panel("one")->window()->geometry(), QRect(60, 70, 300, 260));
    }

    void ownWorkspacesCanBeMadeRenamedMirroredSharedAndDeleted()
    {
        QWidget window;
        window.resize(900, 600);
        auto *host = new PanelHost(AppContext {}, new QLabel("canvas"), &window);
        host->add({ "one", "Panel", Qt::RightDockWidgetArea, false, 0, {},
            [](const AppContext &, QWidget *parent) -> QWidget * { return new QLabel(parent); } });
        window.show();
        QTemporaryDir dir;
        QSettings storage(dir.filePath("pages.ini"), QSettings::IniFormat);
        PageManager pages(host, &storage);
        pages.activate("draw");
        host->open("one");

        const QString id = pages.addPage("Mine");
        QCOMPARE(pages.currentPage(), id);
        QVERIFY(pages.renamePage(id, "Cleanup"));
        QVERIFY(!pages.renamePage("draw", "No"));
        pages.mirror();
        QCOMPARE(host->groups(PanelHost::Area::Left).size(), 1);
        QCOMPARE(host->groups(PanelHost::Area::Right).size(), 0);

        // Looking at another one changes nothing for good.
        pages.preview("animate");
        pages.endPreview();
        QCOMPARE(host->groups(PanelHost::Area::Left).size(), 1);

        const QByteArray file = pages.exportPage(id);
        QVERIFY(pages.importPage("not a workspace").isEmpty());
        QVERIFY(pages.removePage(id));
        QCOMPARE(pages.currentPage(), QString("draw"));
        const QString again = pages.importPage(file);
        QCOMPARE(pages.page(again)->title, QString("Cleanup"));
        QCOMPARE(host->groups(PanelHost::Area::Left).size(), 1);

        PageManager later(host, &storage); // The next start
        QVERIFY(later.page(again));
    }

    void pagesIgnoreMissingPanels()
    {
        QTemporaryDir dir;
        QSettings storage(dir.filePath("pages.ini"), QSettings::IniFormat);
        PanelHost host(AppContext {}, new QLabel("canvas")); // Nothing registered
        PageManager pages(&host, &storage);
        pages.activate("composite");
        QCOMPARE(pages.currentPage(), QStringLiteral("composite"));
        pages.switchTo("animate");
        pages.saveCurrent();
        QCOMPARE(pages.pages().size(), 6);
        for (auto area : { PanelHost::Area::Left, PanelHost::Area::Right, PanelHost::Area::Bottom })
            QVERIFY(host.groups(area).isEmpty());
    }

    // --- Cut information -------------------------------------------------------
    void cutInfoAppliesWithUndo()
    {
        Document doc;
        QVERIFY(doc.scene().cut.isEmpty());
        CutInfoDialog dlg(&doc);
        QVERIFY(!dlg.apply()); // Nothing changed: no undo step
        const int before = doc.undoStack()->count();

        CutInfo c;
        c.title = "Summer Ghost";
        c.episode = "05";
        c.part = "A";
        c.scene = "12";
        c.cut = "068";
        c.artist = "Aoi";
        c.memo = "Wind in the hair";
        c.slateOnRenders = true;
        dlg.setInfo(c);
        QVERIFY(dlg.apply());
        QCOMPARE(doc.undoStack()->count(), before + 1);
        QCOMPARE(doc.scene().cut.cut, QStringLiteral("068"));
        QCOMPARE(doc.scene().cut.title, QStringLiteral("Summer Ghost"));
        QVERIFY(doc.scene().cut.slateOnRenders);
        QVERIFY(!dlg.apply()); // Same values again

        doc.undoStack()->undo();
        QVERIFY(doc.scene().cut.isEmpty());
        doc.undoStack()->redo();
        QCOMPARE(doc.scene().cut.artist, QStringLiteral("Aoi"));
        QCOMPARE(doc.scene().cut.memo, QStringLiteral("Wind in the hair"));

        // A new dialog shows the stored values.
        CutInfoDialog again(&doc);
        QCOMPARE(again.info().part, QStringLiteral("A"));
        QCOMPARE(CutInfoDialog::chipText(doc.scene().cut), QStringLiteral("C.068 · A"));
        QVERIFY(CutInfoDialog::chipText(CutInfo()).isEmpty());
    }

    // --- Scene presets ---------------------------------------------------------
    void scenePresets_()
    {
        const auto presets = scenePresets();
        QCOMPARE(presets.size(), 10);
        QCOMPARE(presets.at(0).id, QStringLiteral("tv"));
        QCOMPARE(presets.at(0).width, 1920);
        QCOMPARE(presets.at(0).height, 1080);
        QCOMPARE(presets.at(0).frameCount(), 144);
        QCOMPARE(presets.at(1).width, 2338);
        QCOMPARE(presets.at(1).height, 1653);
        QCOMPARE(presets.at(2).width, 1080);
        QCOMPARE(presets.at(2).height, 1920);
        QCOMPARE(presets.at(3).width, 3840);
        QVERIFY(presets.last().isCustom());
        for (const ScenePreset &p : presets)
            QVERIFY(!p.name.isEmpty());
    }

    void startScreenFieldsPresetsAndRecent()
    {
        WelcomeDialog dlg;
        auto *width = dlg.findChild<QLineEdit *>(QStringLiteral("newWidth"));
        auto *create = dlg.findChild<QPushButton *>(QStringLiteral("createScene"));
        QVERIFY(width && create);
        width->setText(QStringLiteral("960*2"));
        ScenePreset p;
        QVERIFY(dlg.currentSettings(&p));
        QCOMPARE(p.width, 1920);
        width->setText(QStringLiteral("wide"));
        QVERIFY(!create->isEnabled());

        // Own presets are saved and come back.
        width->setText(QStringLiteral("640"));
        dlg.saveAsPreset(QStringLiteral("Small test"));
        QCOMPARE(ownScenePresets().size(), 1);
        QCOMPARE(ownScenePresets().first().width, 640);
        removeOwnScenePreset(QStringLiteral("Small test"));
        QVERIFY(ownScenePresets().isEmpty());

        // Recent files: search, sort by name, pin, remove.
        QTemporaryDir dir;
        Preferences *prefs = Preferences::instance();
        prefs->clearRecentFiles();
        QStringList files;
        for (const char *name : { "banana.wpro", "apple.wpro", "cherry.wpro" }) {
            QFile f(dir.filePath(QString::fromLatin1(name)));
            QVERIFY(f.open(QIODevice::WriteOnly));
            prefs->addRecentFile(f.fileName());
            files << QFileInfo(f.fileName()).absoluteFilePath();
        }
        dlg.setSortByName(true);
        QCOMPARE(dlg.shownFiles(), QStringList({ files[1], files[0], files[2] }));
        dlg.setPinned(files[2], true);
        QCOMPARE(dlg.shownFiles().first(), files[2]);
        dlg.setSearch(QStringLiteral("ban"));
        QCOMPARE(dlg.shownFiles(), QStringList { files[0] });
        dlg.setSearch(QString());
        dlg.removeRecent(files[2]);
        QCOMPARE(dlg.shownFiles().size(), 2);
        QVERIFY(prefs->pinnedFiles().isEmpty());
        dlg.setSortByName(false);
        prefs->clearRecentFiles();
    }

    void searchFiltersGroupsAndSwitchesSettings()
    {
        PaletteEntry::Kind kind;
        QString rest;
        QVERIFY(paletteFilter(QStringLiteral("b ink"), &kind, &rest));
        QVERIFY(kind == PaletteEntry::Kind::Brush);
        QCOMPARE(rest, QStringLiteral("ink"));
        QVERIFY(!paletteFilter(QStringLiteral("brush"), &kind, &rest));

        QVector<PaletteEntry> entries;
        addPaletteExtras(entries, nullptr);
        entries << entry(QStringLiteral("action:x.save"), QStringLiteral("Save pen"), QStringLiteral("File"));
        CommandPalette palette;
        palette.setEntries(entries, {});
        // Nothing typed: brushes and settings wait.
        QCOMPARE(palette.listedKeys(), QStringList { QStringLiteral("action:x.save") });
        palette.setQuery(QStringLiteral("b pen"));
        QVERIFY(!palette.listedKeys().isEmpty());
        for (const QString &key : palette.listedKeys())
            QVERIFY(key.startsWith(QStringLiteral("brush:")));

        // A toggle switches in the list, which stays open.
        const bool before = Preferences::instance()->overwriteCells();
        palette.setQuery(QStringLiteral("s overwrite"));
        QCOMPARE(palette.listedKeys().first(), QStringLiteral("setting:general.overwrite"));
        palette.show();
        QTest::keyClick(palette.findChild<QLineEdit *>(), Qt::Key_Return);
        QCOMPARE(Preferences::instance()->overwriteCells(), !before);
        QVERIFY(palette.isVisible());
        Preferences::instance()->setOverwriteCells(before);
    }

    void barsCanBeArranged()
    {
        QWidget bar;
        auto *row = new QHBoxLayout(&bar);
        BarCustomiser custom(QStringLiteral("testBar"), &bar, row, nullptr);
        QHash<QString, QPushButton *> buttons;
        for (const char *id : { "a", "b", "c" }) {
            auto *b = new QPushButton(QString::fromLatin1(id), &bar);
            row->addWidget(b);
            buttons.insert(QString::fromLatin1(id), b);
            custom.addItem(QString::fromLatin1(id), b);
        }
        custom.load();
        bar.show();
        custom.setHidden(QStringLiteral("b"), true);
        QVERIFY(!buttons["b"]->isVisibleTo(&bar));
        custom.move(QStringLiteral("c"), 0);
        QCOMPARE(custom.shownIds(), QStringList({ "c", "a" }));

        ActionManager::instance()->add(QStringLiteral("test.bar"), QStringLiteral("Bar Thing"), {}, "Test");
        QVERIFY(custom.add(QStringLiteral("cmd:test.bar")));
        QVERIFY(custom.add(QStringLiteral("brush:") + BrushLibrary::instance()->allPresets().first()->id));
        QVERIFY(!custom.add(QStringLiteral("brush:gone")));
        QCOMPARE(custom.shownIds().size(), 4);

        // A click in "Customise" mode hides or shows.
        custom.setEditing(true);
        QVERIFY(buttons["b"]->isVisibleTo(&bar));
        QTest::mouseClick(buttons["a"], Qt::LeftButton);
        QVERIFY(!custom.shownIds().contains(QStringLiteral("a")));
        custom.setEditing(false);

        // What was arranged comes back.
        QWidget again;
        auto *row2 = new QHBoxLayout(&again);
        BarCustomiser second(QStringLiteral("testBar"), &again, row2, nullptr);
        for (const char *id : { "a", "b", "c" }) {
            auto *b = new QPushButton(&again);
            row2->addWidget(b);
            second.addItem(QString::fromLatin1(id), b);
        }
        second.load();
        QCOMPARE(second.shownIds(), custom.shownIds());
        second.reset();
        QCOMPARE(second.shownIds(), QStringList({ "a", "b", "c" }));
    }

    void toolSlotsKeepAndRecall()
    {
        QVERIFY(ActionManager::instance());
        bool registered = false;
        for (const CommandInfo &c : CommandRegistry::commands())
            registered = registered || c.id == QLatin1String("tools.useSlot9");
        QVERIFY(registered);
        Document doc;
        CanvasView canvas(&doc, nullptr);
        ToolManager tools(&doc, &canvas);
        tools.setCurrentTool(QStringLiteral("eraser"));
        Preferences::instance()->settings().remove(QStringLiteral("toolSlots"));
        QVERIFY(!recallToolSlot(2, doc, tools));
        tools.currentTool()->setBrushSize(33);
        storeToolSlot(2, doc, tools);
        tools.currentTool()->setBrushSize(5);
        tools.setCurrentTool(QStringLiteral("brush"));
        QVERIFY(recallToolSlot(2, doc, tools));
        QCOMPARE(tools.currentTool()->id(), QStringLiteral("eraser"));
        QCOMPARE(tools.currentTool()->brushSize(), 33.0);
    }

    void tooltipPictures()
    {
        for (const char *name : { "fill", "wand", "liquify", "contour", "cutter", "width", "smooth",
                 "close-gap", "perspective", "mirror" }) {
            const QString tip = kit::tipWithPicture(QStringLiteral("Name"), QString::fromLatin1(name));
            QVERIFY2(tip.contains(QStringLiteral("data:image/png")), name);
        }
        QCOMPARE(kit::tipWithPicture(QStringLiteral("Name"), QStringLiteral("none")), QStringLiteral("Name"));
    }

    // --- Brush options bar -----------------------------------------------------
    void brushOptionsBarEditsSettings()
    {
        QTemporaryDir brushDir;
        BrushLibrary::instance()->setUserFolder(brushDir.path());
        BrushTool brush;
        std::unique_ptr<QWidget> bar(brush.createOptionsBar(nullptr));
        QVERIFY(bar);
        const auto sliders = bar->findChildren<BarSlider *>();
        QCOMPARE(sliders.size(), 3); // Size, opacity, stabilizer strength
        BarSlider *size = sliders.at(0);
        const double before = brush.brushSize();
        QCOMPARE(size->value(), before);
        size->setValue(42);
        QCOMPARE(brush.brushSize(), before); // setValue is silent
        emit size->valueChanged(42);
        QCOMPARE(brush.brushSize(), 42.0);
        emit sliders.at(1)->valueChanged(50);
        QCOMPARE(brush.brushOpacity(), 0.5);
        brush.editPreset([&](BrushPreset &p) { p.size = before; p.opacity = 1.0; });
        brush.flushPreset();
        QVERIFY(bar->findChild<QToolButton *>(QStringLiteral("brushPresetButton")));
    }

    // --- Colour chips ------------------------------------------------------------
    void colourChipsSwap()
    {
        Document doc;
        ColourChips chips(&doc);
        chips.resize(chips.sizeHint());
        const ColorId a = doc.currentColor(), b = doc.secondaryColor();
        QVERIFY(a != b);
        QSignalSpy asked(&chips, &ColourChips::clicked);
        QTest::mouseClick(&chips, Qt::LeftButton, {}, QPoint(chips.width() - 5, chips.height() - 6));
        QCOMPARE(doc.currentColor(), b);
        QCOMPARE(doc.secondaryColor(), a);
        QCOMPARE(asked.count(), 0);
        QTest::mouseClick(&chips, Qt::LeftButton, {}, QPoint(8, 8));
        QCOMPARE(asked.count(), 1); // The front one opens the colour panel
        QCOMPARE(doc.currentColor(), b);
        doc.swapColors();
        QCOMPARE(doc.currentColor(), a);
    }

    void zoomIsTypedInTheStatusPill()
    {
        Document doc;
        CanvasView canvas(&doc);
        canvas.resize(800, 600);
        StatusPill pill(&doc, &canvas);
        pill.show();
        QWidget *zoom = pill.findChild<QLabel *>(QStringLiteral("zoomLabel"));
        QVERIFY(zoom);
        QTest::mouseClick(zoom, Qt::LeftButton);
        auto *field = pill.findChild<QLineEdit *>();
        QVERIFY(field);
        field->setText(QStringLiteral("137 %"));
        QTest::keyClick(field, Qt::Key_Return);
        QVERIFY(qAbs(canvas.zoom() - 1.37) < 1e-6);
        QCOMPARE(pill.zoomText(), QStringLiteral("137%"));
    }

    void failedSaveAsKeepsPreviousPath()
    {
        QStandardPaths::setTestModeEnabled(true);
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        MainWindow w;
        const QString good = dir.filePath("a.wpro");
        QVERIFY(w.saveAsPath(good));
        QCOMPARE(w.document()->filePath(), good);
        QTimer::singleShot(0, [] {
            if (QWidget *m = QApplication::activeModalWidget())
                m->close();
        });
        QTimer t;
        t.setInterval(10);
        QObject::connect(&t, &QTimer::timeout, [] {
            if (QWidget *m = QApplication::activeModalWidget())
                m->close();
        });
        t.start();
        QVERIFY(!w.saveAsPath(dir.filePath("missing/dir/b.wpro")));
        t.stop();
        QCOMPARE(w.document()->filePath(), good);
    }

    void untitledAutosaveCanBeRecovered()
    {
        QStandardPaths::setTestModeEnabled(true);
        QDir().mkpath(QFileInfo(MainWindow::untitledAutosavePath()).absolutePath());
        MainWindow w;
        QVERIFY(io::saveScene(w.document()->scene(), MainWindow::untitledAutosavePath()));
        QVERIFY(w.recoverUntitledAutosave(false));
        QVERIFY(w.document()->filePath().isEmpty());
        QVERIFY(w.document()->isModified());
        QTemporaryDir dir;
        QVERIFY(w.saveAsPath(dir.filePath("c.wpro")));
        QVERIFY(!QFileInfo::exists(MainWindow::untitledAutosavePath()));
    }
};

QTEST_MAIN(TestShell)
#include "tst_shell.moc"
