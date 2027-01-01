#include "agent/HttpServer.h"
#include "agent/Mcp.h"
#include "agent/OAuth.h"
#include "agent/Tunnel.h"
#include "core/Document.h"
#include "app/CommandRegistry.h"
#include "app/Preferences.h"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QCryptographicHash>
#include <QDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMainWindow>
#include <QPushButton>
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
    QByteArray body, session, head;
    QJsonObject json() const { return QJsonDocument::fromJson(body).object(); }
};

struct Fixture {
    Document doc;
    agent::http::Status info;
    QByteArray auth, host;
    void start(quint16 port = 0, agent::http::Access access = agent::http::Access::Key)
    {
        info = agent::http::start({ &doc }, port, access);
        host = "127.0.0.1:" + QByteArray::number(info.port);
        const auto key = agent::http::bearerToken(&doc).toLatin1();
        auth = key.isEmpty() ? QByteArray() : "Authorization: Bearer " + key + "\r\n";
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
        result.head = raw.left(end + 2);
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

    void theWindowHasOneSwitch()
    {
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
        auto *local = dialog->findChild<QCheckBox *>("mcpLocal");
        auto *url = dialog->findChild<QLineEdit *>("mcpUrl");
        auto *copy = dialog->findChild<QPushButton *>("mcpUrlCopy");
        auto *program = dialog->findChild<QPushButton *>("mcpProgramCopy");
        auto *files = dialog->findChild<QCheckBox *>("mcpFiles");
        QVERIFY(local && url && copy && program && files);
        QVERIFY(!local->isChecked() && !agent::http::status(&doc).running);
        QVERIFY(!window.findChild<QWidget *>("mcpIndicator"));
        local->click();
        const auto info = agent::http::status(&doc);
        QVERIFY(info.running && !url->isHidden());
        QCOMPARE(url->text(), info.url);
        QVERIFY(agent::http::bearerToken(&doc).isEmpty()); // No key needed
        copy->click();
        QCOMPARE(QApplication::clipboard()->text(), info.url);
        QVERIFY(window.findChild<QWidget *>("mcpIndicator"));
        QVERIFY(Preferences::instance()->value("mcp/on").toBool()); // Also next time
        dialog->close();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QVERIFY(agent::http::status(&doc).running);
        dialog = open();
        local = dialog->findChild<QCheckBox *>("mcpLocal");
        QVERIFY(local->isChecked());
        local->click();
        QVERIFY(!agent::http::status(&doc).running);
        QVERIFY(!Preferences::instance()->value("mcp/on").toBool());
    }

    void openOnThisComputerButNotForWebPages()
    {
        Fixture f;
        f.start(0, agent::http::Access::Open);
        QVERIFY(f.auth.isEmpty());
        QVERIFY(!agent::http::clientConfiguration(&f.doc)["mcpServers"].toObject()["widerpro"].toObject().contains("headers"));
        const auto id = f.send(f.request(init)).session;
        QVERIFY(!id.isEmpty());
        QVERIFY(f.send(f.request(draw, id)).body.contains("ok 1 L"));
        const auto port = QByteArray::number(f.info.port);
        QCOMPARE(f.send(f.request(init).replace(f.host, "localhost:" + port)).code, 200);
        // A page in the browser, and a name that somebody pointed at us.
        QCOMPARE(f.send(f.request(draw, id, "Origin: https://example.org\r\n")).code, 403);
        QCOMPARE(f.send(f.request(draw, id, "Origin: null\r\n")).code, 403);
        QCOMPARE(f.send(f.request(draw, id).replace(f.host, "evil.example.org:" + port)).code, 403);
        QCOMPARE(f.send(QByteArray(f.request(draw, id)).replace("application/json;", "text/plain;")).code, 415);
        QCOMPARE(f.doc.undoStack()->count(), 1);
    }

    void severalCallsAtOnceAreAllAnswered()
    {
        Fixture f;
        f.start(0, agent::http::Access::Open);
        const auto id = f.send(f.request(init)).session;
        QString script = "ly+ Many\n";
        for (int i = 0; i < 3000; ++i)
            script += QString("P %1 20 300 %2 700 500\n").arg(i % 900).arg(i % 800);
        QJsonObject big { { "jsonrpc", "2.0" }, { "id", 5 }, { "method", "tools/call" },
            { "params", QJsonObject { { "name", "wp_do" }, { "arguments", QJsonObject { { "script", script } } } } } };
        QList<QTcpSocket *> sockets;
        QObject keep;
        for (int i = 0; i < 6; ++i) {
            auto *s = new QTcpSocket(&keep);
            s->setProxy(QNetworkProxy::NoProxy);
            s->connectToHost(QHostAddress::LocalHost, f.info.port);
            QVERIFY(s->waitForConnected(1000));
            s->write(f.request(i ? draw : QJsonDocument(big).toJson(QJsonDocument::Compact), id));
            sockets << s;
        }
        for (auto *s : std::as_const(sockets)) {
            QTRY_COMPARE_WITH_TIMEOUT(s->state(), QAbstractSocket::UnconnectedState, 20000);
            const auto raw = s->readAll();
            QVERIFY2(raw.startsWith("HTTP/1.1 200") && raw.contains("ok "), raw.left(300));
        }
        QCOMPARE(f.doc.undoStack()->count(), 6);
    }

    void speaksOlderVersions()
    {
        Fixture f;
        f.start(0, agent::http::Access::Open);
        const auto r = f.send(f.request(QByteArray(init).replace("2025-11-25", "2025-06-18")));
        QCOMPARE(r.json()["result"].toObject()["protocolVersion"].toString(), "2025-06-18");
        QCOMPARE(f.send(f.request(draw, r.session, "MCP-Protocol-Version: 2025-06-18\r\n")).code, 200);
        QCOMPARE(f.send(f.request(draw, r.session, "MCP-Protocol-Version: 1999-01-01\r\n")).code, 400);
        const auto odd = f.send(f.request(QByteArray(init).replace("2025-11-25", "2099-01-01")));
        QCOMPARE(odd.json()["result"].toObject()["protocolVersion"].toString(), "2025-11-25");
    }

    // ---- From the internet ----

    void theOutsideNeedsASignIn()
    {
        Fixture f;
        agent::OAuth auth;
        auth.setBase("https://abc-def.trycloudflare.com");
        f.info = agent::http::openPublic({ &f.doc }, &auth);
        QVERIFY(f.info.running);
        QVERIFY(!agent::http::status(&f.doc).running); // The other door stays shut
        f.host = "abc-def.trycloudflare.com"; // As the tunnel passes it on
        auto r = f.send(f.request(init));
        QCOMPARE(r.code, 401);
        QVERIFY(r.head.contains("WWW-Authenticate: Bearer resource_metadata=\"https://abc-def.trycloudflare.com/.well-known/oauth-protected-resource/mcp\""));
        f.auth = "Authorization: Bearer wrong\r\n";
        QCOMPARE(f.send(f.request(init)).code, 401);
        f.auth.clear();
        const auto get = [&](const QByteArray &path) {
            return f.send("GET " + path + " HTTP/1.1\r\nHost: " + f.host + "\r\n\r\n");
        };
        const auto post = [&](const QByteArray &path, const QByteArray &type, const QByteArray &body) {
            return f.send("POST " + path + " HTTP/1.1\r\nHost: " + f.host + "\r\nContent-Type: " + type
                + "\r\nContent-Length: " + QByteArray::number(body.size()) + "\r\n\r\n" + body);
        };
        QCOMPARE(get("/.well-known/oauth-protected-resource/mcp").json()["resource"].toString(), "https://abc-def.trycloudflare.com/mcp");
        QCOMPARE(get("/mcp").code, 401);
        QCOMPARE(get("/").code, 401);
        const QByteArray back = "https://chat.example.org/back";
        const auto client = post("/register", "application/json", "{\"client_name\":\"Chat\",\"redirect_uris\":[\"" + back + "\"]}")
                                .json()["client_id"].toString().toLatin1();
        QVERIFY(!client.isEmpty());
        const QByteArray verifier = "0123456789012345678901234567890123456789012345";
        const QByteArray challenge = QCryptographicHash::hash(verifier, QCryptographicHash::Sha256)
                                         .toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals);
        const QByteArray ask = "response_type=code&client_id=" + client + "&redirect_uri=" + back.toPercentEncoding()
            + "&code_challenge=" + challenge + "&code_challenge_method=S256&state=s1";
        r = get("/authorize?" + ask);
        QCOMPARE(r.code, 200);
        QVERIFY(r.head.contains("text/html") && r.head.contains("X-Frame-Options: DENY"));
        r = post("/authorize", "application/x-www-form-urlencoded", ask + "&pin=" + auth.code().remove(' ').toLatin1());
        QCOMPARE(r.code, 302);
        const auto at = r.head.indexOf("code=") + 5;
        const QByteArray code = r.head.mid(at, r.head.indexOf('&', at) - at);
        r = post("/token", "application/x-www-form-urlencoded", "grant_type=authorization_code&code=" + code + "&client_id=" + client
                + "&redirect_uri=" + back.toPercentEncoding() + "&code_verifier=" + verifier);
        QCOMPARE(r.code, 200);
        f.auth = "Authorization: Bearer " + r.json()["access_token"].toString().toLatin1() + "\r\n";
        const auto id = f.send(f.request(init)).session;
        QVERIFY(!id.isEmpty());
        QVERIFY(f.send(f.request(draw, id)).body.contains("ok 1 L"));
        // A tunnel may hand the body on in pieces.
        auto wire = f.request(draw, id);
        const auto split = wire.indexOf("\r\n\r\n") + 4;
        QByteArray head = wire.left(split);
        head.replace("Content-Length: " + QByteArray::number(draw.size()), "Transfer-Encoding: chunked");
        QVERIFY(f.send(head + QByteArray::number(20, 16) + "\r\n" + draw.left(20) + "\r\n" + QByteArray::number(draw.size() - 20, 16) + "\r\n"
                          + draw.mid(20) + "\r\n0\r\n\r\n").body.contains("ok 1 L"));
        QCOMPARE(f.send(head + "zz\r\n").code, 400);
        QCOMPARE(f.doc.undoStack()->count(), 2);
        // Scripts use a key. Signing everybody out ends both.
        f.auth = "Authorization: Bearer " + agent::http::publicKey().toLatin1() + "\r\n";
        QCOMPARE(f.send(f.request(init)).code, 200);
        f.auth = "Authorization: Bearer " + r.json()["access_token"].toString().toLatin1() + "\r\n";
        auth.revokeAll();
        QCOMPARE(f.send(f.request(init)).code, 401);
        f.host = "127.0.0.1:" + QByteArray::number(f.info.port);
        QCOMPARE(f.send(f.request(init)).code, 403);
        agent::http::closePublic(&f.doc);
        QVERIFY(!agent::http::publicStatus(&f.doc).running);
    }

    void tunnelReadsItsAddress()
    {
        QCOMPARE(agent::Tunnel::findAddress("2027-01-01T00:00:00Z INF |  https://big-red-fox-42.trycloudflare.com            |"),
            "https://big-red-fox-42.trycloudflare.com");
        QVERIFY(agent::Tunnel::findAddress("see https://developers.cloudflare.com/cloudflare-one/ and https://api.trycloudflare.com/tunnel").isEmpty());
        QVERIFY(agent::Tunnel::findAddress("https://a-b.trycloudflare.com.example.org/").isEmpty());
#ifndef Q_OS_WIN
        const QString fake = settingsDir.filePath("fake-tunnel");
        QFile file(fake);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("#!/bin/sh\necho \"$@\" > \"$0.args\"\necho \"INF https://one-two-three.trycloudflare.com\" >&2\nexec sleep 30\n");
        file.close();
        file.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        agent::Tunnel::setProgram(fake);
        agent::Tunnel tunnel;
        tunnel.start(4711);
        QTRY_COMPARE(tunnel.state(), agent::Tunnel::State::On);
        QCOMPARE(tunnel.url(), "https://one-two-three.trycloudflare.com");
        QFile args(fake + ".args");
        QVERIFY(args.open(QIODevice::ReadOnly));
        QVERIFY(args.readAll().contains("--url http://127.0.0.1:4711"));
        tunnel.stop();
        QCOMPARE(tunnel.state(), agent::Tunnel::State::Off);
        agent::Tunnel::setProgram("/nowhere/at/all");
        tunnel.start(1);
        QTRY_COMPARE(tunnel.state(), agent::Tunnel::State::Failed);
        agent::Tunnel::setProgram({});
#endif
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
        QCOMPARE(f.send(QByteArray(valid).replace(f.host, "example.org")).code, 403);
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
        QCOMPARE(old, f.auth); // Clients need not be set up again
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
