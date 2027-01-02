// The script of `wp_help production` makes a whole shot without a person, and
// every line of it is quick. The numbers are in docs/MCP.md.

#include "agent/Mcp.h"
#include "agent/Output.h"
#include "core/Document.h"
#include "core/Scene.h"
#include "panels/PanelRegistry.h"

#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QJsonArray>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QtTest>

using namespace wp;

class TestProduction : public QObject {
    Q_OBJECT

private slots:
    void theWholeShot()
    {
        QTemporaryDir folder;
        agent::setFilesFolder(folder.path());
        Document doc;
        AppContext ctx;
        ctx.doc = &doc;
        agent::McpSession session(ctx);
        const auto call = [&](const QString &tool, const char *key, const QString &value, bool &error) {
            const QJsonObject out = session.call(tool, { { key, value } });
            error = out.value("isError").toBool();
            return out.value("content").toArray().at(0).toObject().value("text").toString();
        };
        const auto megabytes = [] {
            QFile status(QStringLiteral("/proc/self/status"));
            if (status.open(QIODevice::ReadOnly))
                for (const QByteArray &line : status.readAll().split('\n'))
                    if (line.startsWith("VmRSS:"))
                        return line.mid(6).trimmed().split(' ').first().toInt() / 1024;
            return 0;
        };
        const int before = megabytes();
        bool error = false;
        QString help = call("wp_help", "topic", "production", error);
        QVERIFY(!error);
        help.remove(0, help.indexOf('\n') + 1);
        const QStringList blocks = help.trimmed().split("\n\n");
        QVERIFY(help.count('\n') <= 30);
        qsizetype sent = 0, got = 0;
        qint64 all = 0;
        for (const QString &block : blocks) {
            QElapsedTimer clock;
            clock.start();
            const QString said = call("wp_do", "script", block, error);
            const qint64 took = clock.elapsed();
            all += took;
            sent += block.size();
            got += said.size();
            qInfo("%lld ms, %d sent, %d back: %s", took, int(block.size()), int(said.size()),
                qPrintable(block.section('\n', 0, 0)));
            if (error && block.startsWith("render shot.mp4")) {
                qWarning("no film here (%s), a picture instead", qPrintable(said));
                call("wp_do", "script", "render shot.png 72", error);
            }
            QVERIFY2(!error, qPrintable(block.left(80) + ": " + said));
        }
        qInfo("%d blocks, %lld ms, %d characters sent, %d received", int(blocks.size()), all, int(sent), int(got));
        qInfo("memory %d MB before, %d MB after", before, megabytes());
        QVERIFY(QFile::exists(folder.filePath("shot.wpro")));
        QVERIFY(!doc.scene().nodes.isEmpty());
        bool failed = false;
        call("wp_do", "script", "render last.png 72", failed);
        QVERIFY(!failed);
        const QString keep = qEnvironmentVariable("WP_SHOT");
        if (!keep.isEmpty())
            QFile::copy(folder.filePath("last.png"), keep);
    }
};

QTEST_MAIN(TestProduction)
#include "tst_agent_production.moc"
