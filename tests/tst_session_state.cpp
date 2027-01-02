// Back to the frame and colour a project was left at (G204), the time worked on
// it (G78) and what playback really shows (G190).
#include "app/SessionState.h"
#include "app/shell/PlaybackMeter.h"
#include "core/Document.h"
#include "io/ProjectIO.h"

#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest>

using namespace wp;

class tst_SessionState : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { QStandardPaths::setTestModeEnabled(true); }

    void aProjectOpensWhereItWasLeft()
    {
        Document doc;
        const ColorId red = freeColor(QColor(200, 30, 30));
        {
            ResumeState resume(&doc, nullptr);
            doc.resetScene(Scene::createDefault());
            doc.setFilePath(QStringLiteral("/somewhere/a.wpro"));
            QCoreApplication::processEvents();
            doc.setCurrentFrame(7);
            doc.setCurrentColor(red);
            // Another project comes: the first one's place is put away.
            doc.resetScene(Scene::createDefault());
            doc.setFilePath(QStringLiteral("/somewhere/b.wpro"));
            QCoreApplication::processEvents();
            QCOMPARE(doc.currentFrame(), 0);
            doc.resetScene(Scene::createDefault());
            doc.setFilePath(QStringLiteral("/somewhere/a.wpro"));
            QTRY_COMPARE(doc.currentFrame(), 7);
            QCOMPARE(doc.currentColor(), red);
        }
    }

    void workIsCountedAndSaved()
    {
        Document doc;
        doc.resetScene(Scene::createDefault());
        WorkClock clock(&doc, nullptr);
        const bool modified = doc.isModified();
        for (int i = 0; i < 18; ++i)
            clock.step(true);
        clock.step(false);
        QCOMPARE(workedSeconds(doc), 180);
        QCOMPARE(doc.isModified(), modified);
        QCOMPARE(WorkClock::text(180), QStringLiteral("3m"));
        QCOMPARE(WorkClock::text(3900), QStringLiteral("1h 05m"));
        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("w.wpro"));
        QString error;
        QVERIFY2(io::saveScene(doc.scene(), path, &error), qPrintable(error));
        const auto back = io::loadScene(path, &error);
        QVERIFY(back);
        QCOMPARE(back->cut.workSeconds, 180);
    }

    void theMeterSaysWhenFramesAreDropped()
    {
        QCOMPARE(PlaybackMeter::reading(23.4, 24), QStringLiteral("24 fps"));
        QCOMPARE(PlaybackMeter::reading(15, 24), QStringLiteral("15 of 24 fps"));
    }
};

QTEST_MAIN(tst_SessionState)
#include "tst_session_state.moc"
