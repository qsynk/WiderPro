// Recording as the artist meets it: agreeing once, one click to start and
// stop, and a recording that lives through what they do.
#include "agent/Dataset.h"
#include "agent/Wpl.h"
#include "agent/replay/Library.h"
#include "agent/replay/RecordButton.h"
#include "app/CommandRegistry.h"
#include "app/MainWindow.h"
#include "app/Preferences.h"
#include "core/Document.h"
#include "core/Scene.h"

#include <QApplication>
#include <QCheckBox>
#include <QDialog>
#include <QDir>
#include <QElapsedTimer>
#include <QPushButton>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>

using namespace wp;
using namespace wp::agent;

namespace {
void run(const AppContext &ctx, const char *id)
{
    for (const auto &cmd : CommandRegistry::commands())
        if (cmd.id == QLatin1String(id))
            cmd.run(ctx);
}
QStringList recordings()
{
    return QDir(recordingsRoot()).entryList({ "*.db" }, QDir::Files);
}
}

class TestRecord : public QObject {
    Q_OBJECT
    QTemporaryDir m_home;
private slots:
    void initTestCase()
    {
        qputenv("HOME", m_home.path().toUtf8()); // Recordings of its own
        QStandardPaths::setTestModeEnabled(true);
        cleanup();
    }
    void cleanup()
    {
        Preferences::instance()->setValue("training/consent", QString());
        Preferences::instance()->setValue("training/everyProject", false);
        QDir(recordingsRoot()).removeRecursively();
    }

    void agreeOnceThenOneClick()
    {
        MainWindow w;
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        QTRY_VERIFY(w.findChild<RecordButton *>());
        auto *button = w.findChild<RecordButton *>();
        QCOMPARE(button->state(), RecordButton::State::Idle);

        // The first click asks. Nothing is ticked for the artist.
        int asked = 0;
        const auto answer = [&](bool agree) {
            QTimer::singleShot(0, &w, [&asked, agree] {
                auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
                if (!dialog)
                    return;
                ++asked;
                QCheckBox *adult = nullptr;
                for (auto *box : dialog->findChildren<QCheckBox *>())
                    if (box->text().contains("18"))
                        adult = box;
                QPushButton *start = nullptr;
                for (auto *b : dialog->findChildren<QPushButton *>())
                    if (b->text() == "Turn on recording")
                        start = b;
                if (adult && start && !adult->isChecked() && !start->isEnabled() && agree) {
                    adult->setChecked(true);
                    start->click();
                } else {
                    dialog->reject();
                }
            });
        };
        answer(false);
        button->click();
        QCOMPARE(asked, 1);
        QCOMPARE(button->state(), RecordButton::State::Idle);
        QVERIFY(recordings().isEmpty());

        answer(true);
        button->click();
        QCOMPARE(asked, 2);
        QCOMPARE(button->state(), RecordButton::State::Recording);
        QVERIFY(!Preferences::instance()->value("training/consent").toString().isEmpty());
        QCOMPARE(recordings().size(), 1);

        button->click(); // Stop
        QCOMPARE(button->state(), RecordButton::State::Idle);
        button->click(); // Start again, without a question
        QCOMPARE(asked, 2);
        QCOMPARE(button->state(), RecordButton::State::Recording);
        run(w.context(), "training.pause");
        QCOMPARE(button->state(), RecordButton::State::Paused);
        run(w.context(), "training.pause");
        button->click();
        QTRY_COMPARE(recordings().size(), 2);
    }

    void everyProjectStartsByItself()
    {
        Preferences::instance()->setValue("training/consent", "2027-01-01T00:00:00");
        Preferences::instance()->setValue("training/everyProject", true);
        MainWindow w;
        w.show();
        QTRY_VERIFY(w.findChild<RecordButton *>());
        auto *button = w.findChild<RecordButton *>();
        QTRY_COMPARE(button->state(), RecordButton::State::Recording);
        const auto first = recordings().size();
        w.document()->resetScene(Scene::createDefault()); // A new project
        QTRY_COMPARE(recordings().size(), first + 1);
        QCOMPARE(button->state(), RecordButton::State::Recording);
        button->click();
    }

    // Nothing that was drawn may be missing, however the recording ends.
    void everyStepIsKeptHoweverItEnds_data()
    {
        QTest::addColumn<QString>("end");
        for (const char *end : { "stop", "new project", "close the window" })
            QTest::newRow(end) << QString::fromLatin1(end);
    }
    void everyStepIsKeptHoweverItEnds()
    {
        QFETCH(QString, end);
        Preferences::instance()->setValue("training/consent", "2027-01-01T00:00:00");
        int expected = 0;
        {
            MainWindow w;
            w.show();
            QTRY_VERIFY(w.findChild<RecordButton *>());
            auto *button = w.findChild<RecordButton *>();
            button->click();
            QCOMPARE(button->state(), RecordButton::State::Recording);
            Journal *log = Journal::active(w.document());
            QVERIFY(log);
            for (int i = 0; i < 400; ++i) {
                const auto r = draw(*w.document(), QStringLiteral("P 2 0 %1 %2 500 500").arg(i * 2).arg(i));
                QVERIFY2(!r.error, qPrintable(r.text));
                for (int n = 0; n < 4; ++n)
                    w.document()->setCurrentFrame(n % 2);
            }
            expected = log->count();
            w.document()->undoStack()->setClean();
            if (end == "stop")
                button->click();
            else if (end == "new project") {
                w.document()->resetScene(Scene::createDefault());
                QTRY_COMPARE(recordings().size(), 2);
                QCOMPARE(button->state(), RecordButton::State::Recording);
            }
            else
                w.close();
        }
        // Whoever forgets to stop is recorded in the new project as well.
        QCOMPARE(recordings().size(), end == "new project" ? 2 : 1);
        int most = 0;
        QString last;
        bool picture = false;
        for (const QString &file : recordings()) {
            Store db(recordingsRoot() + "/" + file, false);
            QVERIFY(db.good());
            if (db.count() > most) {
                most = db.count();
                last = db.read(most).action;
                picture = db.hasSnapshot(most);
            }
        }
        QVERIFY(expected > 2000);
        QVERIFY2(most >= expected, qPrintable(QStringLiteral("%1 of %2").arg(most).arg(expected)));
        // The program itself ends a recording before its window goes.
        if (end != "close the window") {
            QCOMPARE(last, QStringLiteral("end"));
            QVERIFY(picture);
        }
    }

    // A program that is ended while many steps wait has to leave a file with
    // everything but the last moment.
    void aBusyWriterSavesAllTheSame()
    {
        QTemporaryDir dir;
        Document doc;
        Store db(dir.filePath("busy.db"), true);
        Journal log({ &doc }, [&](const Step &s) { return db.append(s, s.picture.get(), "rough"); });
        QElapsedTimer t;
        t.start();
        for (int i = 0; t.elapsed() < 2500; ++i) // Without coming back to the event loop
            log.note(QStringLiteral("fr %1").arg(i));
        Store seen(dir.filePath("busy.db"), false); // As another program sees it now
        QVERIFY(seen.good());
        QVERIFY2(seen.count() > log.count() / 4, qPrintable(QStringLiteral("%1 of %2").arg(seen.count()).arg(log.count())));
        QCOMPARE(db.saved(), seen.count());
    }

    // Switching or adding a timeline used to end the recording without a word.
    void timelinesDoNotEndTheRecording()
    {
        QTemporaryDir dir;
        Document doc;
        Store db(dir.filePath("session.db"), true);
        Journal log({ &doc }, [&](const Step &s) { return db.append(s, s.picture.get(), "rough"); });
        QVERIFY(!draw(doc, "ly+ A\nR 10 10 200 200").error);
        QVERIFY(doc.addTimeline("Two", true));
        QVERIFY(!draw(doc, "ly+ B\nR 300 300 200 200").error);
        QVERIFY(doc.switchTimeline("Timeline 1"));
        QVERIFY(!draw(doc, "ly+ C\nR 500 500 200 200").error);
        QVERIFY(log.good());
        log.checkpoint("end");
        Replay replay;
        QVERIFY(db.seek(replay, db.count()));
        const auto scene = replay.scene(0);
        QVERIFY(scene);
        QCOMPARE(scene->otherTimelines.size(), 1u);
        QCOMPARE(scene->root->children.size(), doc.scene().root->children.size());
    }
};

QTEST_MAIN(TestRecord)
#include "tst_record.moc"
