// Saving returns at once and writes in the background: drawing goes on, the
// mark for unsaved changes stays honest, and nothing is lost on the way out.

#include "LargeProject.h"
#include "app/MainWindow.h"
#include "app/ProjectSaver.h"
#include "core/Document.h"
#include "io/ProjectContainer.h"

#include <QCloseEvent>
#include <QDir>
#include <QElapsedTimer>
#include <QMessageBox>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTimer>
#include <QUndoStack>
#include <QtTest>

using namespace wp;

namespace {

std::unique_ptr<Scene> heavy()
{
    return wptest::largeProject({ 4, 100, 30000, 24, 400, 640, 480 });
}

void addStroke(Document &doc, float width = 5)
{
    doc.setCurrentLayer(doc.scene().drawingLayers().first()->uid);
    Layer *l = doc.currentLayer();
    if (l->drawings.empty())
        doc.createDrawing(l->uid, 0);
    Drawing d = l->drawings.begin()->second;
    VectorStroke s;
    s.uid = newUid();
    s.width = width;
    s.points = { { QPointF(0, 0) }, { QPointF(10, 10) } };
    d.layer(ArtLayer::Line).strokes.append(s);
    doc.setDrawing(l->uid, d, "stroke");
}

qsizetype strokes(const Scene &scene)
{
    return scene.drawingLayers().first()->drawings.begin()->second.layer(ArtLayer::Line)
        .strokes.size();
}

} // namespace

class TestBackgroundSave : public QObject {
    Q_OBJECT

    QTemporaryDir m_dir;
    QString path(const char *name) { return m_dir.filePath(QString::fromLatin1(name)); }

private slots:
    void initTestCase() { QStandardPaths::setTestModeEnabled(true); }

    void saveReturnsAtOnceAndOnlyTheWrittenStateCountsAsSaved()
    {
        MainWindow w;
        Document &doc = *w.document();
        doc.resetScene(heavy(), path("draw.wpro"));
        addStroke(doc);
        const qsizetype written = strokes(doc.scene());
        QElapsedTimer t;
        t.start();
        QVERIFY(w.save());
        const qint64 blocked = t.elapsed();
        QVERIFY2(blocked < 150, qPrintable(QString::number(blocked)));
        addStroke(doc); // Drawn while the file is being written
        QVERIFY(w.waitForSaves());
        QVERIFY(doc.isModified());
        const auto file = io::loadScene(path("draw.wpro"));
        QVERIFY(file);
        QCOMPARE(strokes(*file), written);
        // Saved again, now all of it is on the disk.
        QVERIFY(w.save());
        QVERIFY(w.waitForSaves());
        QVERIFY(!doc.isModified());
    }

    void aSecondSaveWritesTheNewestState()
    {
        MainWindow w;
        Document &doc = *w.document();
        doc.resetScene(heavy(), path("twice.wpro"));
        addStroke(doc);
        QVERIFY(w.save());
        addStroke(doc);
        QVERIFY(w.save());
        addStroke(doc);
        QVERIFY(w.save());
        QVERIFY(w.waitForSaves());
        QVERIFY(!doc.isModified());
        const auto file = io::loadScene(path("twice.wpro"));
        QCOMPARE(strokes(*file), strokes(doc.scene()));
    }

    void numberedSavesQueueUnderTheirOwnNumbers()
    {
        MainWindow w;
        Document &doc = *w.document();
        doc.resetScene(heavy(), path("take.wpro"));
        QVERIFY(w.saveIncremental());
        QVERIFY(w.saveIncremental());
        QVERIFY(w.waitForSaves());
        QCOMPARE(doc.filePath(), path("take_002.wpro"));
        QVERIFY(QFileInfo::exists(path("take_001.wpro")));
    }

    void aSaveStopsTheAutosaveWithoutWaitingForIt()
    {
        ProjectSaver saver(nullptr);
        QList<ProjectSaver::Result> results;
        connect(&saver, &ProjectSaver::finished, this,
            [&](const ProjectSaver::Result &r) { results.append(r); });
        const std::shared_ptr<const Scene> scene = heavy();
        QVERIFY(saver.autosave({ path("auto.autosave"), scene }));
        QElapsedTimer t;
        t.start();
        saver.save({ path("auto.wpro"), scene });
        QVERIFY2(t.elapsed() < 50, qPrintable(QString::number(t.elapsed())));
        QVERIFY(saver.wait(nullptr));
        QTRY_COMPARE(results.size(), 2);
        QVERIFY(results[0].request.autosave && results[0].cancelled);
        QVERIFY(!results[1].request.autosave && results[1].ok);
        QVERIFY(!QFileInfo::exists(path("auto.autosave")));
        QVERIFY(io::loadScene(path("auto.wpro")));
    }

    void aFailedSaveSaysSoAndKeepsTheProjectUnsaved()
    {
        MainWindow w;
        Document &doc = *w.document();
        addStroke(doc);
        doc.setFilePath(path("no/such/folder/a.wpro"));
        QString said;
        QTimer answer;
        connect(&answer, &QTimer::timeout, this, [&] {
            if (auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) {
                said = box->text();
                box->accept();
            }
        });
        answer.start(20);
        QVERIFY(w.save());
        QVERIFY(!w.waitForSaves());
        QTRY_VERIFY(said.contains("Could not save"));
        QVERIFY(doc.isModified());
    }

    void closingWaitsForTheSave()
    {
        auto *w = new MainWindow;
        w->document()->resetScene(heavy(), path("close.wpro"));
        addStroke(*w->document());
        QVERIFY(w->save());
        QCloseEvent event;
        QApplication::sendEvent(w, &event);
        QVERIFY(event.isAccepted());
        delete w;
        const auto file = io::loadScene(path("close.wpro"));
        QVERIFY(file);
        QCOMPARE(file->drawingLayers().size(), 4);
    }

    void aWindowThatIsDestroyedStillWritesWhatWasAsked()
    {
        {
            MainWindow w;
            w.document()->resetScene(heavy(), path("gone.wpro"));
            QVERIFY(w.save());
            QVERIFY(w.save());
        }
        QVERIFY(io::loadScene(path("gone.wpro")));
    }

    void autosaveWritesChangesOnceAndCanBeRecovered()
    {
        MainWindow w;
        Document &doc = *w.document();
        doc.resetScene(heavy(), path("work.wpro"));
        QVERIFY(w.save());
        QVERIFY(w.waitForSaves());
        addStroke(doc);
        const QString backup = path("work.wpro.autosave");
        QVERIFY(QMetaObject::invokeMethod(&w, "autosave"));
        QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(backup), 20000);
        const auto saved = io::loadScene(backup);
        QVERIFY(saved);
        QCOMPARE(strokes(*saved), strokes(doc.scene()));
        QVERIFY(doc.isModified());
        // Nothing new: nothing is written.
        QTest::qWait(50);
        QVERIFY(QFile::remove(backup));
        QVERIFY(QMetaObject::invokeMethod(&w, "autosave"));
        QTest::qWait(200);
        QVERIFY(!QFileInfo::exists(backup));
    }

    void aDamagedFileOpensAndIsKept()
    {
        const auto scene = wptest::largeProject({ 1, 3, 30, 7, 12, 320, 240 });
        QVERIFY(io::saveScene(*scene, path("hurt.wpro")));
        QFile f(path("hurt.wpro"));
        QVERIFY(f.open(QIODevice::ReadWrite));
        f.seek(20);
        f.write("\x11\x22\x33");
        f.close();
        MainWindow w;
        QVERIFY(w.openFile(path("hurt.wpro")));
        QVERIFY(w.document()->isModified());
        QVERIFY(QFileInfo::exists(path("hurt.wpro.damaged")));
        for (QWidget *widget : QApplication::topLevelWidgets())
            if (auto *box = qobject_cast<QMessageBox *>(widget))
                box->close();
    }
};

QTEST_MAIN(TestBackgroundSave)
#include "tst_background_save.moc"
