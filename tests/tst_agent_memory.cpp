// What long MCP sessions keep in memory.

#include "agent/Mcp.h"
#include "core/Document.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTest>
#include <QUndoStack>

using namespace wp;

namespace {
double memoryMb()
{
    QFile f("/proc/self/statm");
    if (!f.open(QIODevice::ReadOnly))
        return 0;
    return f.readAll().split(' ').value(1).toDouble() * 4096 / 1e6;
}
} // namespace

class TstAgentMemory : public QObject {
    Q_OBJECT
private slots:
    void longSession_data()
    {
        QTest::addColumn<bool>("bitmap");
        QTest::newRow("vector") << false;
        QTest::newRow("bitmap") << true;
    }
    void longSession()
    {
        QFETCH(bool, bitmap);
        Document doc;
        doc.resetScene(Scene::createDefault());
        doc.setSceneSettings(3840, 2160, 24, 48, Qt::white);
        doc.modifyLayer(doc.currentLayerUid(), "mode",
            [bitmap](Layer &l) { l.artMode.fill(bitmap ? ArtMode::Bitmap : ArtMode::Vector); });
        AppContext ctx;
        ctx.doc = &doc;
        agent::McpSession mcp(ctx);
        auto send = [&](const QString &script) {
            const QJsonObject r = mcp.call("wp_do", { { "script", script } });
            const QString t = r["content"].toArray()[0].toObject()["text"].toString();
            QVERIFY2(!r["isError"].toBool(), qPrintable(t));
        };
        const double start = memoryMb();
        QElapsedTimer t;
        t.start();
        for (int i = 0; i < 60; ++i) {
            QString s = "sz 8\n";
            for (int k = 0; k < 20; ++k)
                s += QString("col #%1\nP %2 100 %3 900 %4 200\n").arg(i * 4000 + k * 77, 6, 16, QLatin1Char('0')).arg(20 + k * 45).arg(40 + k * 40).arg(980 - k * 40);
            send(s);
            if (i % 20 == 19)
                qInfo() << i + 1 << "batches" << int(memoryMb() - start) << "MB more," << t.elapsed() << "ms," << doc.undoStack()->count() << "undo steps";
        }
        // It was 2000 MB when each step kept the whole layer twice.
        if (start > 0)
            QVERIFY2(memoryMb() - start < 600, qPrintable(QString::number(memoryMb() - start)));
        // Everything can still be taken back.
        const auto painted = [&doc]() {
            const Drawing *d = doc.currentDrawing();
            return d && !d->layer(ArtLayer::Line).isEmpty();
        };
        QVERIFY(painted());
        while (doc.undoStack()->canUndo())
            doc.undoStack()->undo();
        QVERIFY(!painted());
        doc.undoStack()->clear();
        qInfo() << "without undo" << int(memoryMb() - start) << "MB more";
    }
};
QTEST_MAIN(TstAgentMemory)
#include "tst_agent_memory.moc"
