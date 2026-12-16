// Universal shell: pages, command palette ranking, radial menu slots, cut
// information, quick resize maths, scene presets and the brush options bar.

#include "app/MainWindow.h"
#include "app/shell/BarWidgets.h"
#include "canvas/CanvasBar.h"
#include "canvas/CanvasView.h"
#include "io/ProjectIO.h"
#include "app/shell/CanvasInteraction.h"
#include "app/shell/CommandPalette.h"
#include "app/shell/CutInfoDialog.h"
#include "app/shell/PageManager.h"
#include "app/shell/RadialMenu.h"
#include "app/shell/RailWidgets.h"
#include "app/shell/ToolOptionsBar.h"
#include "app/welcome/ScenePresets.h"
#include "core/BrushLibrary.h"
#include "core/Document.h"
#include "tools/BrushTool.h"
#include "widgets/ClipBox.h"

#include <QComboBox>
#include <QLineEdit>
#include <QDockWidget>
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
        QMainWindow window;
        window.setCentralWidget(new QLabel("canvas"));
        QHash<QString, QDockWidget *> docks;
        const QStringList ids { "toolproperties", "colour", "layers", "timeline", "onionskin",
            "substitutions", "timesheet", "reference", "layerproperties", "camera", "effects" };
        for (const QString &id : ids) {
            auto *dock = new QDockWidget(id, &window);
            dock->setObjectName("dock_" + id);
            dock->setWidget(new QLabel(id));
            const bool bottom = id == "timeline" || id == "substitutions";
            window.addDockWidget(bottom ? Qt::BottomDockWidgetArea : Qt::RightDockWidgetArea, dock);
            docks.insert(id, dock);
        }
        window.show();
        PageManager pages(&window, &docks, &storage);
        pages.setBaseState(window.saveState());
        QSignalSpy spy(&pages, &PageManager::pageChanged);

        pages.activate("draw");
        QCOMPARE(pages.currentPage(), QStringLiteral("draw"));
        QVERIFY(!docks["toolproperties"]->isHidden());
        QVERIFY(!docks["colour"]->isHidden());
        QVERIFY(!docks["layers"]->isHidden());
        QVERIFY(!docks["timeline"]->isHidden()); // Flipping drawings while drawing
        QVERIFY(docks["timesheet"]->isHidden());

        pages.switchTo("animate");
        QVERIFY(!docks["timeline"]->isHidden());
        QVERIFY(!docks["onionskin"]->isHidden());
        QVERIFY(docks["toolproperties"]->isHidden());

        pages.switchTo("timesheet");
        QVERIFY(!docks["timesheet"]->isHidden());
        QCOMPARE(window.dockWidgetArea(docks["timesheet"]), Qt::LeftDockWidgetArea);
        QVERIFY(docks["timeline"]->isHidden());

        // The user closes Colour on the Draw page: it stays closed next time.
        pages.switchTo("draw");
        docks["colour"]->hide();
        pages.switchTo("paint");
        QVERIFY(!docks["colour"]->isHidden()); // Paint shows Colour
        pages.switchTo("draw");
        QVERIFY(docks["colour"]->isHidden());
        QVERIFY(!docks["toolproperties"]->isHidden());
        QVERIFY(pages.hasSavedLayout("draw"));

        // Reset Page brings back the built-in panels.
        pages.resetPage("draw");
        QVERIFY(!pages.hasSavedLayout("draw"));
        QVERIFY(!docks["colour"]->isHidden());

        // Unknown pages are ignored; the stored current page survives.
        pages.switchTo("nonexistent");
        QCOMPARE(pages.currentPage(), QStringLiteral("draw"));
        pages.switchTo("export");
        QCOMPARE(PageManager::storedCurrentPage(storage), QStringLiteral("export"));
        QVERIFY(spy.count() >= 5);
    }

    void pagesIgnoreMissingPanels()
    {
        QTemporaryDir dir;
        QSettings storage(dir.filePath("pages.ini"), QSettings::IniFormat);
        QMainWindow window;
        window.setCentralWidget(new QLabel("canvas"));
        QHash<QString, QDockWidget *> docks; // Nothing registered
        PageManager pages(&window, &docks, &storage);
        pages.activate("composite");
        QCOMPARE(pages.currentPage(), QStringLiteral("composite"));
        pages.switchTo("animate");
        pages.saveCurrent();
        QCOMPARE(pages.pages().size(), 6);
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
        QCOMPARE(presets.size(), 5);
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
        QVERIFY(!chips.swap()); // No background yet
        const auto &swatches = doc.scene().palettes.palettes.first().swatches;
        QVERIFY(swatches.size() >= 3);
        const ColorId a = doc.currentColor();
        const ColorId b = swatches.at(2).id;
        QVERIFY(a != b);
        doc.setCurrentColor(b);
        QCOMPARE(chips.backgroundId(), a);
        QVERIFY(chips.swap());
        QCOMPARE(doc.currentColor(), a);
        QCOMPARE(chips.backgroundId(), b);
        QVERIFY(chips.swap());
        QCOMPARE(doc.currentColor(), b);
    }

    void zoomComboDoesNotInsertTypedValues()
    {
        Document doc;
        CanvasView canvas(&doc);
        CanvasBar bar(&doc, &canvas);
        auto *combo = bar.findChild<QComboBox *>();
        QVERIFY(combo);
        const int count = combo->count();
        combo->show();
        combo->setFocus();
        combo->lineEdit()->selectAll();
        QTest::keyClicks(combo->lineEdit(), "137");
        QTest::keyClick(combo->lineEdit(), Qt::Key_Return);
        QCOMPARE(combo->count(), count);
        QVERIFY(qAbs(canvas.zoom() - 1.37) < 1e-6);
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
