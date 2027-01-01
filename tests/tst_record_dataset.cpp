// Exporting a recording as a dataset: it works for the recordings people really
// have, and says what is wrong when it cannot.
#include "agent/Dataset.h"
#include "agent/Wpl.h"
#include "core/Document.h"
#include "core/Scene.h"
#include "io/ProjectIO.h"

#include <QCryptographicHash>
#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QTest>

using namespace wp;
using namespace wp::agent;

namespace {
// A recording with drawing, painting, a mask, deleted layers, another timeline
// and a pause.
void recordEverything(const QString &path, Document &doc)
{
    doc.setSceneSettings(320, 180, 24, 48, Qt::white);
    Store store(path, true);
    Journal log({ &doc }, [&](const Step &s) { return store.append(s, s.picture.get(), "rough"); });
    const auto script = [&](const char *text) { QVERIFY2(!draw(doc, text).error, text); };
    script("ly+ Ink vec\nP 1 2 300 400\nR 10 10 200 200");
    script("ly+ Paint ras\nR 20 20 100 100\nfr 2\nR 300 300 50 50");
    script("ly+ Gone\nR 1 1 5 5");
    doc.removeLayer(doc.currentLayerUid());
    script("ly+ Masked ras\nR 10 10 500 500\nmask hide\nR 0 0 100 100\nmask end");
    QVERIFY(doc.addTimeline("Second", true));
    script("ly+ Other\nR 30 30 50 50");
    log.pause(true);
    script("ly+ Unseen\nR 40 40 50 50");
    log.pause(false);
    log.note("note the end");
    doc.undoStack()->undo();
    log.checkpoint("end");
    QVERIFY(log.good());
    QVERIFY(store.flush());
}

bool sql(const QString &path, const QString &statement)
{
    bool ok = false;
    {
        auto db = QSqlDatabase::addDatabase("QSQLITE", "damage");
        db.setDatabaseName(path);
        ok = db.open() && QSqlQuery(db).exec(statement);
    }
    QSqlDatabase::removeDatabase("damage");
    return ok;
}

QByteArray contents(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}
}

class TestRecordDataset : public QObject {
    Q_OBJECT
private slots:
    void everythingPeopleDo()
    {
        QTemporaryDir dir;
        Document doc;
        const auto path = dir.filePath("s.db");
        recordEverything(path, doc);
        Store store(path, false);
        DatasetResult result;
        QVERIFY2(exportDataset(store, dir.filePath("out"), "lesson", 4, {}, &result), qPrintable(result.error));
        QVERIFY2(result.leftOut.isEmpty(), qPrintable(result.leftOut.join('\n')));
        QVERIFY(validateDataset(dir.filePath("out")));
        QVERIFY(!QFile::exists(dir.filePath("out/skipped.txt")));
    }

    void damagedStepsAreLeftOutAndListed()
    {
        QTemporaryDir dir;
        Document doc;
        const auto path = dir.filePath("s.db");
        recordEverything(path, doc);
        int count, broken = 0;
        {
            Store store(path, false);
            count = store.count();
            for (int n = 2; n < count && !broken; ++n)
                if (!store.read(n).delta.isEmpty() && !store.read(n).checkpoint)
                    broken = n;
        }
        QVERIFY(broken);
        QVERIFY(sql(path, QStringLiteral("UPDATE steps SET delta=x'00000010ff' WHERE n=%1").arg(broken)));
        Store store(path, false);
        DatasetResult result;
        QVERIFY2(exportDataset(store, dir.filePath("out"), "lesson", 4, {}, &result), qPrintable(result.error));
        QCOMPARE(result.leftOut.size(), 1);
        QVERIFY2(result.leftOut.first().contains(QString::number(broken)), qPrintable(result.leftOut.first()));
        QVERIFY(contents(dir.filePath("out/skipped.txt")).contains(QByteArray::number(broken)));
        QVERIFY(validateDataset(dir.filePath("out")));
        // The log and the labels agree, without the lost steps.
        const auto labels = QJsonDocument::fromJson(contents(dir.filePath("out/labels.json"))).array();
        QCOMPARE(labels.size(), contents(dir.filePath("out/log.wpl")).count('\n'));
        QVERIFY(labels.size() < count);
    }

    // Recordings of the first version kept the whole project as one text.
    void recordingsOfTheOldFormat()
    {
        QTemporaryDir dir;
        Document doc;
        doc.setSceneSettings(320, 180, 24, 48, Qt::white);
        const auto path = dir.filePath("s.db");
        {
            Store store(path, true);
            const auto whole = [&] {
                return QJsonDocument(io::replayCheckpoint(doc.scene())).toJson(QJsonDocument::Compact);
            };
            const auto step = [&](int n, const QByteArray &delta, const QByteArray &state, bool checkpoint) {
                Step s;
                s.number = n;
                s.checkpoint = checkpoint;
                s.action = n == 1 ? "start" : "edit 1";
                s.delta = delta;
                s.hash = QCryptographicHash::hash(state, QCryptographicHash::Sha256);
                QVERIFY(store.append(s, doc.scene(), "line"));
            };
            const auto start = whole();
            step(1, start, start, true);
            QVERIFY(!draw(doc, "ly+ Old\nP 1 2 300 400").error);
            const auto end = whole();
            QByteArray splice;
            QDataStream out(&splice, QIODevice::WriteOnly);
            out << quint32(0) << quint32(0);
            step(2, splice + end, end, false);
        }
        Store store(path, false);
        DatasetResult result;
        QVERIFY2(exportDataset(store, dir.filePath("out"), "lesson", 3, {}, &result), qPrintable(result.error));
        QVERIFY(result.leftOut.isEmpty());
        auto scene = io::loadScene(dir.filePath("out/end.wpro"));
        QVERIFY(scene);
        QCOMPARE(scene->root->children.size(), doc.scene().root->children.size());
    }

    void saysWhatIsWrong()
    {
        QTemporaryDir dir;
        Document doc;
        const auto path = dir.filePath("s.db");
        recordEverything(path, doc);
        Store store(path, false);
        DatasetResult result;
        QVERIFY(QDir().mkdir(dir.filePath("taken")));
        QVERIFY(!exportDataset(store, dir.filePath("taken"), "lesson", 4, {}, &result));
        QVERIFY2(result.error.contains("exists") && result.error.contains("taken"), qPrintable(result.error));
        QCOMPARE(freeFolderName(dir.filePath("taken")), dir.filePath("taken 2"));
        QVERIFY(!exportDataset(store, dir.filePath("no/such/place"), "lesson", 4, {}, &result));
        QVERIFY2(!result.error.isEmpty(), "no reason given");
        // Cancelling is not an error and leaves nothing.
        QVERIFY(!exportDataset(store, dir.filePath("stop"), "lesson", 4, [](double p) { return p < .5; }, &result));
        QVERIFY(result.error.isEmpty());
        QCOMPARE(QDir(dir.path()).entryList({ ".wp-*", "stop" }, QDir::AllEntries | QDir::Hidden).size(), 0);
    }
};

QTEST_MAIN(TestRecordDataset)
#include "tst_record_dataset.moc"
