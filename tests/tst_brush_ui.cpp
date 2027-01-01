// Brush sub-tool panel list model and the brush settings editor.

#include "app/Preferences.h"
#include "core/BrushLibrary.h"
#include "panels/brushes/BrushListModel.h"
#include "panels/brushes/BrushStudio.h"
#include "panels/brushes/BrushesPanel.h"
#include "widgets/OptionsForm.h"

#include <QFile>
#include <QLineEdit>
#include <QListView>
#include <QMimeData>
#include <QScrollBar>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QMenu>
#include <QTest>

using namespace wp;

class TestBrushUi : public QObject {
    Q_OBJECT

    QTemporaryDir m_dir;

private slots:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        QVERIFY(m_dir.isValid());
        BrushLibrary::instance()->setUserFolder(m_dir.path() + QStringLiteral("/brushes"));
    }

    void modelListsGroupAndCachesPreviews()
    {
        auto *lib = BrushLibrary::instance();
        QDir(BrushListModel::previewCacheFolder()).removeRecursively();
        BrushListModel m;
        m.setPreviewSize({ 200, 36 }, 1.0);
        m.setGroup(QString::fromLatin1(brushgroup::Pen));
        const auto presets = lib->presets(QString::fromLatin1(brushgroup::Pen));
        QVERIFY(!presets.isEmpty());
        QCOMPARE(m.rowCount(), int(presets.size()));
        QCOMPARE(m.idAt(0), presets[0]->id);
        QCOMPARE(m.renderedCount(), 0); // Lazy
        // Drawn on a thread: asking does not wait for it.
        QVERIFY(m.preview(0).isNull());
        QTRY_COMPARE(m.previewRenderCount(), 1);
        QVERIFY(!m.preview(0).isNull());
        QCOMPARE(m.previewRenderCount(), 1); // Cached

        // Another list finds it on disk and does not draw it again.
        BrushListModel again;
        again.setPreviewSize({ 200, 36 }, 1.0);
        again.setGroup(QString::fromLatin1(brushgroup::Pen));
        QVERIFY(!again.preview(0).isNull());
        QCOMPARE(again.previewRenderCount(), 0);

        // A settings change draws exactly that preset anew.
        BrushPreset p = *presets[0];
        p.size += 3;
        QVERIFY(lib->updatePreset(p));
        m.preview(0);
        QTRY_COMPARE(m.previewRenderCount(), 2);
        // A new size as well.
        m.setPreviewSize({ 220, 36 }, 1.0);
        m.preview(0);
        QTRY_COMPARE(m.previewRenderCount(), 3);
        QVERIFY(lib->resetPreset(p.id));
    }

    void modelCurrentSelectionAndEraserTool()
    {
        auto *lib = BrushLibrary::instance();
        QCOMPARE(BrushListModel::toolIdForGroup(QString::fromLatin1(brushgroup::Eraser)),
            QStringLiteral("eraser"));
        BrushListModel m;
        m.setGroup(QString::fromLatin1(brushgroup::Pencil));
        const QString id = m.idAt(m.rowCount() - 1);
        lib->setCurrentPresetId(QStringLiteral("brush"), id);
        QCOMPARE(m.currentRow(), m.rowCount() - 1);
        QVERIFY(m.data(m.index(m.currentRow()), BrushListModel::CurrentRole).toBool());
    }

    void panelActionsAndReorder()
    {
        auto *lib = BrushLibrary::instance();
        BrushesPanel panel{ AppContext {} };
        panel.setGroup(QString::fromLatin1(brushgroup::Pen));
        panel.selectId(panel.model()->idAt(0));
        const int before = panel.model()->rowCount();
        const QString copy = panel.duplicateSelected(QStringLiteral("My pen"));
        QVERIFY(!copy.isEmpty());
        QCOMPARE(panel.model()->rowCount(), before + 1);
        QCOMPARE(panel.selectedId(), copy);

        // Activating makes it the brush tool's preset.
        panel.activatePreset(copy);
        QCOMPARE(lib->currentPresetId(QStringLiteral("brush"), {}), copy);

        QVERIFY(panel.renameSelected(QStringLiteral("Renamed")));
        QCOMPARE(lib->preset(copy)->name, QStringLiteral("Renamed"));

        // Drag-and-drop reorder: move the copy to the top.
        const int from = panel.model()->rowOfId(copy);
        QMimeData mime;
        mime.setData(QStringLiteral("application/x-widerpro-brush-id"), copy.toUtf8());
        QVERIFY(panel.model()->dropMimeData(&mime, Qt::CopyAction, 0, 0, {}));
        QVERIFY(from > 0);
        QCOMPARE(panel.model()->idAt(0), copy);

        // Built-ins cannot be deleted, user presets can.
        panel.selectId(panel.model()->idAt(1));
        QVERIFY(!panel.deleteSelected(false));
        panel.selectId(copy);
        QVERIFY(panel.deleteSelected(false));
        QVERIFY(!lib->preset(copy));
        QCOMPARE(panel.model()->rowCount(), before);
    }

    void chipsSearchAndRecent()
    {
        auto *lib = BrushLibrary::instance();
        Preferences::instance()->setValue(QStringLiteral("brushes/recent"), QStringList());
        BrushesPanel panel{ AppContext {} };
        BrushListModel *m = panel.model();
        panel.setGroup(BrushListModel::allGroup());
        QCOMPARE(m->rowCount(), int(lib->allPresets().size()));
        // The brush in use is marked in a mix of groups too.
        const QString ink = lib->presets(QString::fromLatin1(brushgroup::Ink)).last()->id;
        panel.activatePreset(ink);
        QCOMPARE(m->idAt(m->currentRow()), ink);
        QVERIFY(m->data(m->index(m->rowOfId(ink)), BrushListModel::CurrentRole).toBool());

        const QString pencil = lib->presets(QString::fromLatin1(brushgroup::Pencil)).first()->id;
        panel.activatePreset(pencil);
        panel.setGroup(BrushListModel::recentGroup());
        QCOMPARE(m->rowCount(), 2);
        QCOMPARE(m->idAt(0), pencil);

        m->setFilter(m->data(m->index(0), Qt::DisplayRole).toString().left(4).toUpper());
        QVERIFY(m->rowOfId(pencil) >= 0);
        m->setFilter(QStringLiteral("no brush has this name"));
        QCOMPARE(m->rowCount(), 0);
        m->setFilter({});
        QCOMPARE(m->rowCount(), 2);

        // Tiles fill the width; rows are one below the other.
        panel.resize(250, 400);
        panel.setGroup(BrushListModel::allGroup());
        panel.show();
        panel.setGrid(true);
        auto *view = panel.findChild<QListView *>();
        QTRY_COMPARE(view->visualRect(m->index(0)).top(), view->visualRect(m->index(1)).top());
        panel.setGrid(false);
        QTRY_VERIFY(view->visualRect(m->index(0)).top() < view->visualRect(m->index(1)).top());
        QCOMPARE(view->horizontalScrollBar()->maximum(), 0);
        // The other test programs share the settings.
        Preferences::instance()->setValue(QStringLiteral("brushes/recent"), QStringList());
        panel.activatePreset(lib->presets(QString::fromLatin1(brushgroup::Pen)).first()->id);
    }

    void groupsAreMadeNamedOrderedAndRemoved()
    {
        auto *lib = BrushLibrary::instance();
        const QString id = lib->addGroup(QStringLiteral("Trees"));
        QVERIFY(lib->isUserGroup(id));
        BrushesPanel panel{ AppContext {} };
        panel.setGroup(QString::fromLatin1(brushgroup::Pen));
        const QString copy = panel.duplicateSelected(QStringLiteral("Twig"));
        panel.selectId(copy);
        QVERIFY(panel.moveSelectedTo(id));
        panel.setGroup(id);
        QCOMPARE(panel.model()->rowCount(), 1);
        QVERIFY(lib->renameGroup(id, QStringLiteral("Forest")));
        QVERIFY(lib->moveGroup(id, 0));
        // Names and order are there again after a restart.
        lib->setUserFolder(lib->userFolder());
        QCOMPARE(lib->groups().first().id, id);
        QCOMPARE(lib->groups().first().name, QStringLiteral("Forest"));
        QCOMPARE(lib->preset(copy)->group, id);
        // Built-in groups stay; removing one's own keeps its brushes.
        QVERIFY(!lib->removeGroup(QString::fromLatin1(brushgroup::Pen)));
        QVERIFY(lib->removeGroup(id));
        QCOMPARE(lib->preset(copy)->group, QString::fromLatin1(brushgroup::Decoration));
        lib->removePreset(copy);
    }

    void favouritesAndTheMenu()
    {
        auto *lib = BrushLibrary::instance();
        BrushesPanel panel{ AppContext {} };
        panel.setGroup(QString::fromLatin1(brushgroup::Pen));
        panel.selectId(panel.model()->idAt(1));
        const QString id = panel.selectedId();
        std::unique_ptr<QMenu> menu(panel.brushMenu());
        QStringList offered;
        QAction *favourite = nullptr;
        for (QAction *a : menu->actions()) {
            offered << a->text();
            if (a->text() == QStringLiteral("Favourite"))
                favourite = a;
        }
        for (const char *wanted : { "Edit...", "Duplicate", "Rename...", "Move to group", "Share...", "Reset", "Delete" })
            QVERIFY2(offered.contains(QString::fromLatin1(wanted)), wanted);
        QVERIFY(favourite);
        favourite->trigger();
        panel.setGroup(BrushListModel::favouriteGroup());
        QCOMPARE(panel.model()->rowCount(), 1);
        QCOMPARE(panel.model()->idAt(0), id);
        BrushListModel::setFavourite(id, false);
        QVERIFY(lib->preset(id));
    }

    void importExportRoundTrip()
    {
        auto *lib = BrushLibrary::instance();
        BrushesPanel panel{ AppContext {} };
        panel.setGroup(QString::fromLatin1(brushgroup::Ink));
        panel.selectId(panel.model()->idAt(0));
        const QString path = m_dir.path() + QStringLiteral("/out.wpbrush");
        QVERIFY(panel.exportSelected(path));
        QVERIFY(QFile::exists(path));
        const QStringList ids = panel.importFiles({ path });
        QCOMPARE(ids.size(), 1);
        QVERIFY(lib->preset(ids[0]));
        QCOMPARE(panel.selectedId(), ids[0]);
        QVERIFY(panel.importFiles({ m_dir.path() + QStringLiteral("/missing.wpbrush") }).isEmpty());
        lib->removePreset(ids[0]);
    }

    void editorRoundTrip()
    {
        auto *lib = BrushLibrary::instance();
        const QString id = lib->presets(QString::fromLatin1(brushgroup::Pen)).first()->id;
        BrushStudio dlg;
        dlg.setPresetId(id);
        auto *size = dlg.findChild<SliderSpin *>(QStringLiteral("size"));
        QVERIFY(size);
        // As a user: click, type, Enter.
        auto type = [](SliderSpin *slider, const QString &text) {
            slider->edit();
            for (auto *field : slider->findChildren<QLineEdit *>())
                if (!field->isHidden()) {
                    field->setText(text);
                    QTest::keyClick(field, Qt::Key_Return);
                }
        };
        type(size, QStringLiteral("21*2"));
        QSignalSpy changed(lib, &BrushLibrary::presetChanged);
        dlg.flush();
        QCOMPARE(changed.size(), 1);
        QCOMPARE(lib->preset(id)->size, 42.0);
        QVERIFY(lib->isModifiedBuiltin(id));

        auto *hard = dlg.findChild<SliderSpin *>(QStringLiteral("hardness"));
        type(hard, QStringLiteral("0.25"));
        const int renders = dlg.previewRenderCount();
        dlg.flush();
        QCOMPARE(lib->preset(id)->tip.hardness, 0.25);
        QVERIFY(renders >= 2);

        // Dynamic: the minimum.
        auto *min = dlg.findChild<SliderSpin *>(QStringLiteral("sizeDynMin"));
        type(min, QStringLiteral("0.6"));
        dlg.flush();
        QCOMPARE(lib->preset(id)->sizeDynamic.minimum, 0.6);

        // Image tip import.
        QImage img(16, 16, QImage::Format_RGB32);
        img.fill(Qt::white);
        dlg.setTipImage(img);
        dlg.flush();
        QCOMPARE(lib->preset(id)->tip.shape, BrushTip::Shape::Image);
        QVERIFY(!lib->preset(id)->tip.image.isNull());

        // Save as new: the new brush has the edits, the built-in one is as before.
        const QString newId = dlg.saveAsNew(QStringLiteral("Edited pen"));
        QVERIFY(!newId.isEmpty() && newId != id);
        QCOMPARE(lib->preset(newId)->size, 42.0);
        QCOMPARE(dlg.presetId(), newId);
        QVERIFY(!lib->isModifiedBuiltin(id));
        dlg.setPresetId(id);
        auto *again = dlg.findChild<SliderSpin *>(QStringLiteral("size"));
        type(again, QStringLiteral("77"));
        dlg.flush();
        QVERIFY(dlg.resetToDefault());
        QVERIFY(!lib->isModifiedBuiltin(id));
        QCOMPARE(lib->preset(id)->size, lib->builtinPreset(id)->size);
        lib->removePreset(newId);
    }
};

QTEST_MAIN(TestBrushUi)
#include "tst_brush_ui.moc"
