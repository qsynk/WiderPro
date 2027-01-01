#include "agent/HttpServer.h"
#include "agent/Mcp.h"
#include "core/Document.h"
#include "app/CommandRegistry.h"
#include "app/Preferences.h"

#include <QApplication>
#include <QClipboard>
#include <QDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMainWindow>
#include <QPushButton>
#include <QSpinBox>
#include <QTabWidget>
#include <QTemporaryDir>

#include <QJsonArray>
#include <QJsonDocument>
#include <QProcess>
#include <QTest>
#include <QtNetwork/QNetworkProxy>
#include <QtNetwork/QTcpServer>
#include <QtNetwork/QTcpSocket>

using namespace wp;

namespace {
const QByteArray init
    = R"({"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-11-25","capabilities":{},"clientInfo":{"name":"test","version":"1"}}})";
const QByteArray draw
    = R"({"jsonrpc":"2.0","id":2,"method":"tools/call","params":{"name":"wp_do","arguments":{"script":"ly+ Ink\nP 20 20 300 300"}}})";

struct Response {
    int code = 0;
    QByteArray body, session;
    QJsonObject json() const { return QJsonDocument::fromJson(body).object(); }
};

struct Fixture {
    Document doc;
    agent::http::Status info;
    QByteArray auth, host;
    void start(quint16 port = 0)
    {
        info = agent::http::start({ &doc }, port);
        host = "127.0.0.1:" + QByteArray::number(info.port);
        auth = "Authorization: Bearer " + agent::http::bearerToken(&doc).toLatin1() + "\r\n";
    }
    QByteArray request(QByteArray body, QByteArray session = { }, QByteArray extra = { },
        QByteArray method = "POST") const
    {
        auto wire = method + " /mcp HTTP/1.1\r\nHost: " + host + "\r\n" + auth + extra;
        if (!session.isEmpty())
            wire += "Mcp-Session-Id: " + session + "\r\n";
        return wire
            + "Content-Type: application/json; charset=utf-8\r\nAccept: application/json, "
              "text/event-stream\r\nContent-Length: "
            + QByteArray::number(body.size()) + "\r\n\r\n" + body;
    }
    Response send(QByteArray wire, bool split = false) const
    {
        QTcpSocket socket;
        socket.setProxy(QNetworkProxy::NoProxy);
        socket.connectToHost(QHostAddress::LocalHost, info.port);
        if (!socket.waitForConnected(1000))
            return { };
        if (split) {
            socket.write(wire.left(12));
            QTest::qWait(5);
            socket.write(wire.mid(12, wire.size() - 14));
            QTest::qWait(5);
            socket.write(wire.right(2));
        } else
            socket.write(wire);
        if (!QTest::qWaitFor(
                [&] { return socket.state() == QAbstractSocket::UnconnectedState; }, 3000))
            return { };
        auto raw = socket.readAll();
        const auto end = raw.indexOf("\r\n\r\n");
        if (end < 0)
            return { };
        auto lines = raw.left(end).split('\n');
        Response result;
        result.code = lines.first().split(' ').value(1).toInt();
        result.body = raw.mid(end + 4);
        int length = -1;
        for (auto line : lines) {
            if (line.startsWith("Mcp-Session-Id: "))
                result.session = line.mid(16).trimmed();
            if (line.startsWith("Content-Length: "))
                length = line.mid(16).trimmed().toInt();
        }
        // HTTP 204 forbids both the Content-Length header and a body.
        if (result.code == 204)
            return length == -1 && result.body.isEmpty() ? result : Response {};
        if (length != result.body.size())
            return { };
        return result;
    }
};
}

class TestHttp : public QObject {
    Q_OBJECT
    QTemporaryDir settingsDir;
private slots:
    void initTestCase()
    {
        QVERIFY(settingsDir.isValid());
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settingsDir.path());
    }

    void desktopSettings()
    {
        QTcpServer occupied;
        occupied.setProxy(QNetworkProxy::NoProxy);
        QVERIFY(occupied.listen(QHostAddress::LocalHost, 0));
        Document doc;
        QMainWindow window;
        AppContext ctx { &doc };
        ctx.window = &window;
        auto open = [&] {
            for (const auto &cmd : CommandRegistry::commands())
                if (cmd.id == "window.mcp")
                    cmd.run(ctx);
            return window.findChild<QDialog *>("mcpSettings");
        };
        auto *dialog = open();
        QVERIFY(dialog);
        auto *tabs = dialog->findChild<QTabWidget *>();
        QVERIFY(tabs);
        tabs->setCurrentIndex(1);
        auto *toggle = dialog->findChild<QPushButton *>("httpToggle");
        auto *port = dialog->findChild<QSpinBox *>("httpPort");
        auto *url = dialog->findChild<QLineEdit *>("httpUrl");
        auto *status = dialog->findChild<QLabel *>("httpStatus");
        auto *copyUrl = dialog->findChild<QPushButton *>("httpCopyUrl");
        auto *copyToken = dialog->findChild<QPushButton *>("httpCopyToken");
        auto *copyJson = dialog->findChild<QPushButton *>("httpCopyJson");
        QVERIFY(toggle && port && url && status && copyUrl && copyToken && copyJson);
        QVERIFY(!agent::http::status(&doc).running);
        QVERIFY(!copyUrl->isEnabled() && !copyToken->isEnabled() && !copyJson->isEnabled());
        port->setValue(occupied.serverPort());
        toggle->click();
        const auto info = agent::http::status(&doc);
        QVERIFY(info.running && info.usedFallback);
        QCOMPARE(url->text(), info.url);
        QVERIFY(status->text().contains(QString::number(occupied.serverPort())));
        QVERIFY(!port->isEnabled());
        QCOMPARE(Preferences::instance()->value("mcp/httpPort").toInt(), int(occupied.serverPort()));
        auto *clipboard = QApplication::clipboard();
        copyUrl->click();
        QCOMPARE(clipboard->text(), info.url);
        copyToken->click();
        const auto token = agent::http::bearerToken(&doc);
        QVERIFY(!token.isEmpty() && clipboard->text() == token);
        copyJson->click();
        QVERIFY(QJsonDocument::fromJson(clipboard->text().toUtf8()).object()
            == agent::http::clientConfiguration(&doc));
        clipboard->clear();
        dialog->close();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QVERIFY(agent::http::status(&doc).running);
        dialog = open();
        QVERIFY(dialog);
        QCOMPARE(dialog->findChild<QTabWidget *>()->currentIndex(), 1);
        toggle = dialog->findChild<QPushButton *>("httpToggle");
        port = dialog->findChild<QSpinBox *>("httpPort");
        url = dialog->findChild<QLineEdit *>("httpUrl");
        auto *stop = window.findChild<QPushButton *>("httpStop");
        QVERIFY(stop && toggle && port && url);
        stop->click();
        toggle->click(); // Stale Stop click before the next UI refresh.
        QVERIFY(!agent::http::status(&doc).running);
        QVERIFY(url->text().isEmpty() && port->isEnabled());
        port->setValue(0);
        toggle->click();
        QVERIFY(agent::http::status(&doc).running);
        QVERIFY(token != agent::http::bearerToken(&doc));
        // Another project does not end the access; writing to it unseen is refused.
        doc.resetScene(std::make_unique<Scene>());
        QVERIFY(agent::http::status(&doc).running);
        agent::http::stop(&doc);
        QTRY_VERIFY(url->text().isEmpty());
    }

    void lifecycle()
    {
        Fixture f;
        QVERIFY(!agent::http::status(&f.doc).running);
        QVERIFY(agent::http::clientConfiguration(&f.doc).isEmpty());
        QVERIFY(!agent::http::start({ }).error.isEmpty());
        f.start();
        QVERIFY2(f.info.running, qPrintable(f.info.error));
        QVERIFY(f.info.port && !f.info.usedFallback);
        QCOMPARE(f.info.url, "http://" + f.host + "/mcp");
        const auto token = agent::http::bearerToken(&f.doc);
        QCOMPARE(token.size(), 43);
        auto config = agent::http::clientConfiguration(&f.doc)["mcpServers"]
                          .toObject()["widerpro"]
                          .toObject();
        QCOMPARE(config["url"].toString(), f.info.url);
        QVERIFY(config["headers"].toObject()["Authorization"].toString() == "Bearer " + token);
        auto initReply = f.send(f.request(init, { }, "Origin: http://" + f.host + "\r\n"), true);
        QCOMPARE(initReply.code, 200);
        QCOMPARE(initReply.session.size(), 43);
        QCOMPARE(initReply.json()["result"].toObject()["protocolVersion"].toString(), "2025-11-25");
        QVERIFY(!initReply.body.contains(token.toLatin1()));
        auto id = initReply.session;
        auto ready
            = f.send(f.request(R"({"jsonrpc":"2.0","method":"notifications/initialized"})", id));
        QCOMPARE(ready.code, 202);
        QVERIFY(ready.body.isEmpty());
        auto tools = f.send(f.request(R"({"jsonrpc":"2.0","id":3,"method":"tools/list"})", id,
            "MCP-Protocol-Version: 2025-11-25\r\n"));
        QCOMPARE(tools.json()["result"].toObject()["tools"].toArray().size(), 5);
        auto reply = f.send(f.request(draw, id));
        QCOMPARE(reply.code, 200);
        QVERIFY(reply.body.contains("ok 1 L"));
        QCOMPARE(f.doc.undoStack()->count(), 1);
        auto read = f.send(f.request(
            R"({"jsonrpc":"2.0","id":4,"method":"tools/call","params":{"name":"wp_get","arguments":{"what":"frame"}}})",
            id));
        QVERIFY(read.body.contains("1 lines box "));
        auto other = f.send(f.request(init));
        QVERIFY(other.session != id && !other.session.isEmpty());
        auto history
            = R"({"jsonrpc":"2.0","id":5,"method":"tools/call","params":{"name":"wp_log"}})";
        QVERIFY(f.send(f.request(history, id)).body.contains("Ink"));
        QVERIFY(!f.send(f.request(history, other.session)).body.contains("Ink"));
        QCOMPARE(f.send(f.request({ }, id, { }, "DELETE")).code, 204);
        QCOMPARE(f.send(f.request(draw, id)).code, 404);
        QCOMPARE(f.send(f.request({ }, other.session, { }, "GET")).code, 405);
        agent::http::stop(&f.doc);
        QVERIFY(!agent::http::status(&f.doc).running);
        QVERIFY(agent::http::bearerToken(&f.doc).isEmpty());
        QCOMPARE(f.send(f.request(init)).code, 0);
    }

    void compactParity()
    {
        Fixture f;
        f.start();
        agent::McpSession local({ &f.doc });
        const auto opened = f.send(f.request(init));
        QCOMPARE(opened.body + "\n", local.receive(init));
        const QList<QByteArray> requests = {
            R"({"jsonrpc":"2.0","id":2,"method":"tools/list"})",
            R"({"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":"wp_get","arguments":{"what":"context"}}})",
            R"({"jsonrpc":"2.0","id":4,"method":"tools/call","params":{"name":"wp_help","arguments":{"topic":"animation"}}})",
            R"({"jsonrpc":"2.0","id":5,"method":"tools/call","params":{"name":"wp_see","arguments":{"size":128}}})",
            R"({"jsonrpc":"2.0","id":6,"method":"tools/call","params":{"name":"wp_do","arguments":{"script":"P 1 2 3"}}})",
        };
        for (const auto &request : requests) {
            const auto reply = f.send(f.request(request, opened.session));
            QCOMPARE(reply.code, 200);
            QCOMPARE(reply.body + "\n", local.receive(request));
        }
        QCOMPARE(f.doc.undoStack()->count(), 0);
    }

    void repeatedAuthenticatedSessions()
    {
        Fixture f;
        f.start();
        QList<QByteArray> ids;
        for (int i = 0; i < 32; ++i) {
            const auto opened = f.send(f.request(init));
            QCOMPARE(opened.code, 200);
            QVERIFY(!opened.session.isEmpty() && !ids.contains(opened.session));
            ids.append(opened.session);
        }
        // The first session must still work after repeated client reconnects.
        const QByteArray query = R"({"jsonrpc":"2.0","id":3,"method":"tools/list"})";
        for (const auto &id : ids) {
            const auto tools = f.send(f.request(query, id));
            QCOMPARE(tools.code, 200);
            QCOMPARE(tools.json()["result"].toObject()["tools"].toArray().size(), 5);
        }
        QCOMPARE(f.send(f.request(draw, ids.first()).replace(f.auth, "")).code, 401);
        QCOMPARE(f.doc.undoStack()->count(), 0);
        QCOMPARE(f.send(f.request(draw, ids.first())).code, 200);
        QCOMPARE(f.doc.undoStack()->count(), 1);
        for (const auto &id : ids)
            QCOMPARE(f.send(f.request({}, id, {}, "DELETE")).code, 204);
        QCOMPARE(f.send(f.request(query, ids.first())).code, 404);
        QCOMPARE(f.send(f.request(init)).code, 200);
    }

    void rejects()
    {
        Fixture f;
        f.start();
        auto id = f.send(f.request(init)).session;
        QVERIFY(!id.isEmpty());
        auto valid = f.request(draw, id);
        QCOMPARE(f.send(QByteArray(valid).replace(f.auth, "")).code, 401);
        QCOMPARE(
            f.send(QByteArray(valid).replace(f.auth, "Authorization: Bearer wrong\r\n")).code, 401);
        QCOMPARE(f.send(QByteArray(valid).replace(f.host, "localhost")).code, 403);
        QCOMPARE(f.send(QByteArray(valid).replace("Host: " + f.host + "\r\n", "")).code, 403);
        QCOMPARE(f.send(QByteArray(valid).replace("/mcp ", "/mcp?token=value ")).code, 404);
        QCOMPARE(f.send(f.request(draw, id, "Origin: null\r\n")).code, 403);
        QCOMPARE(f.send(f.request(draw, id, "Origin: https://example.org\r\n")).code, 403);
        QCOMPARE(f.send(f.request(draw, id, "host: " + f.host + "\r\n")).code, 400);
        QCOMPARE(f.send(f.request(draw, id, f.auth)).code, 400);
        QCOMPARE(f.send(f.request(draw, id, "Transfer-Encoding: chunked\r\n")).code, 400);
        QCOMPARE(f.send(f.request(draw, id, "Content-Length: 0\r\n")).code, 400);
        QCOMPARE(f.send(f.request(draw, id, "MCP-Protocol-Version: invalid\r\n")).code, 400);
        QCOMPARE(f.send(QByteArray(valid).replace("application/json;", "text/plain;")).code, 415);
        QCOMPARE(
            f.send(QByteArray(valid).replace("Content-Length: ", "Content-Length: 999999")).code,
            413);
        QCOMPARE(f.send(f.request(draw)).code, 400);
        QCOMPARE(f.send(f.request(draw, "unknown")).code, 404);
        QCOMPARE(f.send(f.request("{}", id)).code, 400);
        QCOMPARE(f.doc.undoStack()->count(), 0);
    }

    void portAndReset()
    {
        QTcpServer occupied;
        occupied.setProxy(QNetworkProxy::NoProxy);
        QVERIFY(occupied.listen(QHostAddress::LocalHost, 0));
        Fixture f;
        f.start(occupied.serverPort());
        QVERIFY(f.info.running && f.info.usedFallback);
        QCOMPARE(f.info.requestedPort, occupied.serverPort());
        QVERIFY(f.info.port != occupied.serverPort());
        auto old = f.auth;
        auto id = f.send(f.request(init)).session;
        QVERIFY(!id.isEmpty());
        auto manual = occupied.serverPort();
        occupied.close();
        f.start(manual);
        QVERIFY(f.info.running && !f.info.usedFallback);
        QCOMPARE(f.info.port, manual);
        QVERIFY(old != f.auth);
        QCOMPARE(f.send(f.request(init).replace(f.auth, old)).code, 401);
        QCOMPARE(f.send(f.request(draw, id)).code, 404);
        QTcpSocket pending;
        pending.setProxy(QNetworkProxy::NoProxy);
        pending.connectToHost(QHostAddress::LocalHost, manual);
        QVERIFY(pending.waitForConnected(1000));
        pending.write(f.request(init).chopped(1));
        QTest::qWait(20);
        id = f.send(f.request(init)).session;
        f.doc.resetScene(std::make_unique<Scene>());
        // The first write to a project that the client has not seen is refused.
        QVERIFY(f.send(f.request(draw, id)).body.contains("another project"));
        QCOMPARE(f.doc.undoStack()->count(), 0);
        QVERIFY(f.send(f.request(draw, id)).body.contains("ok 1 L"));
        agent::http::stop(&f.doc);
        QTRY_COMPARE(pending.state(), QAbstractSocket::UnconnectedState);
        QVERIFY(!agent::http::status(&f.doc).running);
        QVERIFY(agent::http::clientConfiguration(&f.doc).isEmpty());
        QCOMPARE(f.send(f.request(init)).code, 0);
        agent::http::stop(&f.doc);
    }

    void pythonSdk()
    {
        const auto python = qEnvironmentVariable("WP_MCP_HTTP_PYTHON");
        if (python.isEmpty())
            QSKIP("Set WP_MCP_HTTP_PYTHON to Python with the MCP SDK");
        Fixture f;
        f.start();
        QProcess proc;
        proc.start(python, { QFINDTESTDATA("check_mcp_http.py") });
        QVERIFY(proc.waitForStarted());
        proc.write(
            QJsonDocument(agent::http::clientConfiguration(&f.doc)).toJson(QJsonDocument::Compact));
        proc.closeWriteChannel();
        QTRY_COMPARE_WITH_TIMEOUT(proc.state(), QProcess::NotRunning, 30000);
        QCOMPARE(proc.exitStatus(), QProcess::NormalExit);
        QCOMPARE(proc.exitCode(), 0);
        QCOMPARE(f.doc.undoStack()->count(), 1);
    }
};
QTEST_MAIN(TestHttp)
#include "tst_agent_http.moc"
