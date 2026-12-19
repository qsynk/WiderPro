#include "agent/Store.h"
#include "agent/Wpl.h"
#include "core/Document.h"

#include <QTemporaryDir>
#include <QTest>
using namespace wp;
using namespace wp::agent;
class TestStore : public QObject {
    Q_OBJECT
private slots:
    void reopen()
    {
        QTemporaryDir dir;
        auto path = dir.filePath("画.db");
        Document doc;
        {
            Store missing(path, false);
            QVERIFY(!missing.good());
            QVERIFY(!QFile::exists(path));
        }
        int count;
        {
            Store store(path, true);
            QVERIFY(store.good());
            Journal log(
                { &doc }, [&](const Step &s) { return store.append(s, doc.scene(), "rough"); });
            QVERIFY(log.good());
            QVERIFY(!draw(doc, "ly+ Pen\nP 1 2 10 50\n* 3 10 0").error);
            QVERIFY(log.good());
            QVERIFY(store.flush());
            Store concurrent(path, false);
            QCOMPARE(concurrent.count(), store.count());
            log.checkpoint("end");
            count = store.count();
            QVERIFY(count > 4);
        }
        Store store(path, false);
        QCOMPARE(store.count(), count);
        QCOMPARE(store.checkpoint(count - 1), 1);
        QCOMPARE(store.checkpoint(count), count);
        Replay replay;
        int strokes = 0;
        for (int i = 1; i <= count; ++i) {
            QString phase;
            auto step = store.read(i, &phase);
            QCOMPARE(phase, "rough");
            QVERIFY(replay.apply(step));
            if (!step.pen.isEmpty()) {
                ++strokes;
                auto image = store.snapshot(i);
                QVERIFY(image.startsWith("RIFF") || image.startsWith("\x89PNG"));
            }
        }
        QCOMPARE(strokes, 4);
        QCOMPARE(QImage::fromData(store.snapshot(count)).width(), doc.scene().width);
        auto end = replay.project();
        QVERIFY(store.seek(replay, 1));
        QVERIFY(end != replay.project());
        QVERIFY(store.seek(replay, count - 1));
        QCOMPARE(end, replay.project());
        QVERIFY(!store.seek(replay, count + 1));
        Store overwrite(path, true);
        QVERIFY(!overwrite.good());
    }
};
QTEST_MAIN(TestStore)
#include "tst_agent_store.moc"
