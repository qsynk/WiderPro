// What connected clients can do with the selection area, brush media, bounce
// curves and the length lock (G18, G26, G27, G156, G157, G169).
#include "TestSupport.h"
#include "agent/Controls.h"
#include "agent/Wpl.h"
#include "core/Document.h"

#include <QtTest>

using namespace wp;

class tst_AgentSelection : public QObject {
    Q_OBJECT

private slots:
    void selectsAndWorksOnTheArea()
    {
        Document doc;
        doc.resetScene(Scene::createDefault());
        const auto run = [&doc](const QString &script) { return agent::draw(doc, script, nullptr, nullptr); };
        auto r = run(QStringLiteral("ly+ Flat ras\ncol #202020\nR 300 300 400 400"));
        QVERIFY2(!r.error, qPrintable(r.text));

        r = run(QStringLiteral("sel rect 100 100 300 300\nsel grow 4"));
        QVERIFY2(!r.error, qPrintable(r.text));
        QVERIFY(doc.hasSelection());

        // Rough points outside the square: the lasso keeps to its edge.
        r = run(QStringLiteral(
            "sel lasso 296 296 500 293 706 296 707 500 705 705 500 707 294 704 293 500"));
        QVERIFY2(!r.error, qPrintable(r.text));
        const QRectF box = doc.selection().bounds();
        const double w = doc.scene().width * 0.4, h = doc.scene().height * 0.4;
        QVERIFY2(std::abs(box.width() - w) < 6 && std::abs(box.height() - h) < 6,
            qPrintable(QStringLiteral("%1 x %2").arg(box.width()).arg(box.height())));

        const int layers = int(doc.scene().drawingLayers().size());
        r = run(QStringLiteral("sel copy\nsel none"));
        QVERIFY2(!r.error, qPrintable(r.text));
        QCOMPARE(int(doc.scene().drawingLayers().size()), layers + 1);
        QVERIFY(!doc.hasSelection());

        QVERIFY(run(QStringLiteral("sel grow 2")).error);
        QVERIFY(run(QStringLiteral("sel rect 1 2")).error);
    }

    void brushMediaAreReached()
    {
        Document doc;
        doc.resetScene(Scene::createDefault());
        auto r = agent::draw(doc,
            QStringLiteral("ly+ Deco ras\nbr chain\nP 100 500 900 500\nbr watercolor-round wet=.9 wetpx=12 build=2\n"
                           "P 100 700 900 700"),
            nullptr, nullptr);
        QVERIFY2(!r.error, qPrintable(r.text));
        r = agent::draw(doc, QStringLiteral("br chain ribbon=3\nP 1 1 5 5"), nullptr, nullptr);
        QVERIFY(r.error);
    }

    void aKeyCanArriveWithABounce()
    {
        Document doc;
        doc.resetScene(Scene::createDefault());
        const auto run = [&doc](const QString &script) { return agent::draw(doc, script, nullptr, nullptr); };
        auto r = run(QStringLiteral("len 48\nly+ Ball vec\nO 400 100 500 200\nkey 1 y 0\nkey 48 y 300 bounce"));
        QVERIFY2(!r.error, qPrintable(r.text));
        QVERIFY(doc.currentLayer()->transform.channel(Channel::PosY).keys().size() > 4);

        r = run(QStringLiteral("scene lock"));
        QVERIFY2(!r.error, qPrintable(r.text));
        QVERIFY(doc.scene().cut.lengthLocked);
        run(QStringLiteral("len 90"));
        QCOMPARE(doc.scene().frameCount, 48);
        r = run(QStringLiteral("scene unlock"));
        QVERIFY(!doc.scene().cut.lengthLocked);
    }
};

QTEST_MAIN(tst_AgentSelection)
#include "tst_agent_selection.moc"
