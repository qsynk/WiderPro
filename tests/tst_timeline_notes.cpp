// Camera instructions over a stretch of frames on the timeline (G111).
#include "agent/Wpl.h"
#include "core/Document.h"

#include <QtTest>

using namespace wp;

class tst_TimelineNotes : public QObject {
    Q_OBJECT

private slots:
    void aClientMarksAStretchAndTakesItAway()
    {
        Document doc;
        doc.resetScene(Scene::createDefault());
        const auto run = [&doc](const QString &s) { return agent::draw(doc, s, nullptr, nullptr); };
        auto r = run(QStringLiteral("len 48\nnote 5 16 PAN left"));
        QVERIFY2(!r.error, qPrintable(r.text));
        const auto &notes = doc.scene().timesheet.cameraNotes;
        QCOMPARE(notes.size(), 12);
        QCOMPARE(doc.scene().timesheet.cameraNotes.value(4), QStringLiteral("PAN left"));
        QVERIFY(run(QStringLiteral("note 16 5 x")).error);
        r = run(QStringLiteral("note 5 16 -"));
        QVERIFY2(!r.error, qPrintable(r.text));
        QVERIFY(doc.scene().timesheet.cameraNotes.isEmpty());
    }
};

QTEST_MAIN(tst_TimelineNotes)
#include "tst_timeline_notes.moc"
