// Large and simultaneous work from connected apps: calls wait their turn, long
// scripts are done in slices with the window alive, and nothing is lost.

#include "LargeProject.h"
#include "PerfSupport.h"

#include "agent/Mcp.h"
#include "app/MainWindow.h"
#include "core/Document.h"
#include "core/Scene.h"
#include "panels/PanelRegistry.h"

#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStandardPaths>
#include <QTimer>
#include <QUndoStack>
#include <QtTest>

#include <memory>

using namespace wp;

class TestStress : public QObject {
    Q_OBJECT
    std::unique_ptr<MainWindow> m_window;

    struct Client {
        std::unique_ptr<agent::McpSession> session;
        int sent = 0, answered = 0, refused = 0;
    };

    static QByteArray message(int id, const QString &method, const QJsonObject &params)
    {
        return QJsonDocument(QJsonObject { { "jsonrpc", "2.0" }, { "id", id }, { "method", method }, { "params", params } })
            .toJson(QJsonDocument::Compact);
    }
    static QByteArray doCall(int id, const QString &script)
    {
        return message(id, "tools/call",
            { { "name", "wp_do" }, { "arguments", QJsonObject { { "script", script } } } });
    }
    std::unique_ptr<agent::McpSession> session()
    {
        auto s = std::make_unique<agent::McpSession>(m_window->context());
        s->receive(message(0, "initialize", { { "protocolVersion", "2025-06-18" } }));
        s->receive(QByteArray("{\"jsonrpc\":\"2.0\",\"method\":\"notifications/initialized\"}"));
        return s;
    }
    QString call(agent::McpSession &s, const QString &script, const char *tool = "wp_do")
    {
        const QJsonObject out = s.call(tool, { { "script", script }, { "what", script } });
        if (out.value("isError").toBool())
            qWarning("%s", qPrintable(out.value("content").toArray().at(0).toObject().value("text").toString()));
        return out.value("content").toArray().at(0).toObject().value("text").toString();
    }
    static QString marks(int count, int from = 0)
    {
        QStringList lines;
        for (int i = from; i < from + count; ++i)
            lines << QStringLiteral("P %1 %2 %3 %4").arg(i % 97 * 10).arg(i / 97 % 100 * 10).arg(i % 97 * 10 + 8).arg(i / 97 % 100 * 10 + 6);
        return lines.join('\n');
    }
    qsizetype strokes() const
    {
        qsizetype n = 0;
        Document &doc = *m_window->context().doc;
        const Layer *l = doc.scene().findLayer(doc.currentLayerUid());
        for (const auto &[name, d] : l->drawings)
            for (int a = 0; a < kArtLayerCount; ++a)
                n += d.layer(ArtLayer(a)).strokes.size();
        return n;
    }

private slots:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        m_window = std::make_unique<MainWindow>();
        m_window->resize(1400, 900);
        m_window->show();
        m_window->leaveStart();
    }
    void cleanupTestCase() { m_window.reset(); }

    // Four clients at once: every call waits its turn, none is turned away.
    void manyClientsAtOnce()
    {
        auto first = session();
        call(*first, "new animation 1000x1000 frames=4 discard");
        call(*first, "ly+ Lines vec");
        std::vector<Client> clients(4);
        for (Client &c : clients)
            c.session = session();
        QElapsedTimer clock;
        clock.start();
        std::function<void(int)> send = [&](int k) {
            Client &c = clients[k];
            if (c.sent == 25)
                return;
            const int i = c.sent++;
            c.session->receive(doCall(i + 1, marks(200, k * 10000 + i * 200)), [&, k](const QByteArray &reply) {
                Client &c = clients[k];
                ++c.answered;
                if (reply.contains("\"isError\":true"))
                    { if (!c.refused) qWarning("%s", reply.left(300).constData()); ++c.refused; }
                if (c.sent < 25)
                    QTimer::singleShot(0, this, [&, k] { send(k); });
            });
        };
        for (int k = 0; k < 4; ++k)
            send(k);
        QTRY_VERIFY_WITH_TIMEOUT(clients[0].answered == 25 && clients[1].answered == 25 && clients[2].answered == 25
                && clients[3].answered == 25, int(wptest::perfLimitMs(40000)));
        for (const Client &c : clients)
            QCOMPARE(c.refused, 0);
        QCOMPARE(strokes(), 4 * 25 * 200);
        qInfo("100 scripts of 200 marks from 4 clients: %lld ms", clock.elapsed());
    }

    // 60,000 marks in one script: one undo step, and the window stays alive.
    void aVeryLongScript()
    {
        auto s = session();
        call(*s, "new animation 1000x1000 frames=4 discard");
        call(*s, "ly+ Lines vec");
        QElapsedTimer beat, clock;
        qint64 longest = 0;
        QTimer heart;
        connect(&heart, &QTimer::timeout, this, [&] {
            longest = std::max(longest, beat.restart());
        });
        bool done = false, refused = false;
        const QByteArray request = doCall(1, marks(60000));
        clock.start();
        beat.start();
        heart.start(1);
        s->receive(request, [&](const QByteArray &reply) {
            done = true;
            refused = reply.contains("\"isError\":true");
        });
        const qint64 reading = clock.elapsed();
        beat.restart();
        QTRY_VERIFY_WITH_TIMEOUT(done, int(wptest::perfLimitMs(60000)));
        heart.stop();
        QVERIFY(!refused);
        QCOMPARE(strokes(), 60000);
        QVERIFY2(longest < wptest::perfLimitMs(250), "the window was held too long");
        qInfo("60000 marks: %lld ms (reading %lld ms), the window waited at most %lld ms", clock.elapsed(), reading, longest);
        QElapsedTimer undo;
        undo.start();
        m_window->context().doc->undoStack()->undo();
        qInfo("undo of it: %lld ms", undo.elapsed());
        QCOMPARE(strokes(), 0);
    }

    // A client that goes away leaves the line, and the project stays whole.
    void aClientThatLeaves()
    {
        auto a = session();
        call(*a, "new animation 1000x1000 frames=4 discard");
        call(*a, "ly+ Lines vec");
        auto b = session();
        bool first = false, second = false;
        a->receive(doCall(1, marks(100000)), [&](const QByteArray &) { first = true; });
        b->receive(doCall(1, marks(100, 100000)), [&](const QByteArray &) { second = true; });
        b->leave();
        QTRY_VERIFY_WITH_TIMEOUT(first, int(wptest::perfLimitMs(30000)));
        QTest::qWait(50);
        QVERIFY(!second);
        QCOMPARE(strokes(), 100000);
    }

    // Many layers with many strokes: small things stay quick.
    void aLargeProject()
    {
        m_window->showProject(wptest::largeProject());
        auto s = session();
        call(*s, "scene", "wp_get");
        call(*s, "ly+ Top vec");
        QElapsedTimer clock;
        clock.start();
        call(*s, "P 100 100 200 200");
        const qint64 edit = clock.restart();
        call(*s, "scene", "wp_get");
        const qint64 ask = clock.restart();
        s->call("wp_see", { { "size", 512 } });
        const qint64 see = clock.elapsed();
        qInfo("large project: edit %lld ms, question %lld ms, wp_see %lld ms", edit, ask, see);
        QVERIFY(edit < wptest::perfLimitMs(60));
        QVERIFY(see < wptest::perfLimitMs(400));
    }

    // Projects in many tabs, worked on in turn: nothing is lost.
    void manyTabs()
    {
        auto s = session();
        QElapsedTimer clock;
        clock.start();
        for (int i = 0; i < 12; ++i) {
            call(*s, "new illustration 1000x1000");
            call(*s, "ly+ Paint\ncol #804020\nR 0 0 1000 1000 fill");
        }
        for (int i = 2; i <= 12; ++i) {
            call(*s, QStringLiteral("tab %1").arg(i));
            call(*s, "ly+ Lines vec\nP 10 10 500 500");
            QCOMPARE(strokes(), 1);
        }
        qInfo("12 tabs made and worked on: %lld ms", clock.elapsed());
    }
};

QTEST_MAIN(TestStress)
#include "tst_agent_stress.moc"
