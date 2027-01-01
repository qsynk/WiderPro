#include "agent/Controls.h"
#include "agent/HttpServer.h"
#include "agent/Mcp.h"
#include "app/CommandRegistry.h"
#include "canvas/CanvasView.h"
#include "core/Document.h"
#include "tools/ToolManager.h"

#include <QApplication>
#include <QClipboard>
#include <QDialog>
#include <QFileInfo>
#include <QMainWindow>
#include <QPlainTextEdit>
#include <QPushButton>

#include <QJsonArray>
#include <QJsonDocument>
#include <QTest>
#include <QtNetwork/QNetworkProxy>
#include <QtNetwork/QTcpSocket>

#include <memory>
#include <vector>

using namespace wp;

class TestMcp : public QObject {
    Q_OBJECT
private slots:
    void settings()
    {
        Document doc;
        QMainWindow window;
        AppContext ctx { &doc };
        ctx.window = &window;
        for (const auto &cmd : CommandRegistry::commands()) {
            if (cmd.id == "window.mcp")
                cmd.run(ctx);
        }
        auto *dialog = window.findChild<QDialog *>("mcpSettings");
        QVERIFY(dialog);
        auto *toggle = dialog->findChild<QPushButton *>("mcpToggle");
        auto *copy = dialog->findChild<QPushButton *>("mcpCopy");
        auto *config = dialog->findChild<QPlainTextEdit *>("mcpConfig");
        QVERIFY(toggle && copy && config);
        QVERIFY(!copy->isEnabled());
        toggle->click();
        QVERIFY(copy->isEnabled());
        copy->click();
        const auto json = QApplication::clipboard()->text();
        QCOMPARE(json, config->toPlainText());
        const auto client = QJsonDocument::fromJson(json.toUtf8()).object()["mcpServers"]
                                .toObject()["widerpro"].toObject();
        QVERIFY(QFileInfo(client["command"].toString()).isExecutable());
        const auto first = client["args"].toArray().last().toString();
        QCOMPARE(first.size(), 32);
        QVERIFY(!agent::listen(ctx, "otherServer"));
        toggle->click();
        QVERIFY(config->toPlainText().isEmpty());
        QVERIFY(!copy->isEnabled());
        toggle->click();
        QVERIFY(copy->isEnabled());
        QVERIFY(!config->toPlainText().contains(first));
        // Another project does not end the access.
        const auto second = config->toPlainText();
        doc.resetScene(Scene::createDefault());
        QTest::qWait(450);
        QCOMPARE(config->toPlainText(), second);
        toggle->click();
        QVERIFY(config->toPlainText().isEmpty());
    }

    void gestureReportsRefusal()
    {
        Document doc;
        CanvasView canvas(&doc);
        ToolManager tools(&doc, &canvas);
        canvas.setToolManager(&tools);
        AppContext ctx { &doc, &tools, &canvas };
        const QString stroke = "pen 50 80 9 240 250 9";
        QVERIFY(!agent::control(ctx, "tool pencil")->error);
        doc.currentLayer()->visible = false;
        const auto revision = doc.editSerial();
        const auto hidden = agent::control(ctx, stroke);
        QVERIFY(hidden->error);
        QVERIFY(!hidden->text.startsWith("ok"));
        doc.currentLayer()->visible = true;
        doc.currentLayer()->playback.mode = CelPlayback::Mode::Reverse;
        QVERIFY(agent::control(ctx, stroke)->error);
        QCOMPARE(doc.editSerial(), revision);
        doc.currentLayer()->playback.mode = CelPlayback::Mode::Normal;
        QVERIFY(!agent::control(ctx, "tool eraser")->error);
        QVERIFY(agent::control(ctx, stroke)->error); // Nothing drawn here yet
        QVERIFY(!agent::control(ctx, "tool pencil")->error);
        QVERIFY(!agent::control(ctx, stroke)->error);
        QVERIFY(doc.editSerial() != revision);
    }

    void idleConnectionsDoNotBlockClients()
    {
        Document doc;
        const auto info = agent::http::start({ &doc });
        QVERIFY(info.running);
        auto open = [&] {
            auto socket = std::make_unique<QTcpSocket>();
            socket->setProxy(QNetworkProxy::NoProxy);
            socket->connectToHost(QHostAddress::LocalHost, info.port);
            return socket;
        };
        std::vector<std::unique_ptr<QTcpSocket>> idle;
        for (int i = 0; i < 20; ++i) {
            idle.push_back(open());
            QVERIFY(idle.back()->waitForConnected(1000));
            idle.back()->write("POST /mcp HTTP/1.1\r\n"); // No token
        }
        QTest::qWait(50);
        const QByteArray body = R"({"jsonrpc":"2.0","id":1,"method":"initialize"})";
        const QByteArray wire
            = "POST /mcp HTTP/1.1\r\nHost: 127.0.0.1:" + QByteArray::number(info.port)
            + "\r\nAuthorization: Bearer " + agent::http::bearerToken(&doc).toLatin1()
            + "\r\nContent-Type: application/json\r\nContent-Length: "
            + QByteArray::number(body.size()) + "\r\n\r\n" + body;
        auto client = open();
        QVERIFY(client->waitForConnected(1000));
        client->write(wire);
        QTRY_COMPARE_WITH_TIMEOUT(client->state(), QAbstractSocket::UnconnectedState, 1500);
        QVERIFY(client->readAll().startsWith("HTTP/1.1 200"));
        // Connections that never show the token are dropped soon.
        QTRY_COMPARE_WITH_TIMEOUT(idle.back()->state(), QAbstractSocket::UnconnectedState, 5000);
        agent::http::stop(&doc);
    }

    void protocol()
    {
        Document doc;
        agent::McpSession session({ &doc });
        auto request = [&](QString method, QJsonObject params = { }) {
            QJsonObject msg { { "jsonrpc", "2.0" }, { "id", "id" }, { "method", method },
                { "params", params } };
            const auto bytes = session.receive(QJsonDocument(msg).toJson(QJsonDocument::Compact));
            return QJsonDocument::fromJson(bytes).object();
        };
        auto call = [&](QString name, QJsonObject args = { }) {
            return request("tools/call", { { "name", name }, { "arguments", args } });
        };
        auto text = [](const QJsonObject &response) {
            return response["result"]
                .toObject()["content"]
                .toArray()
                .first()
                .toObject()["text"]
                .toString();
        };
        QVERIFY(request("tools/list").contains("error"));
        QCOMPARE(
            request("initialize")["result"].toObject()["protocolVersion"].toString(), "2025-11-25");
        QVERIFY(
            session.receive(R"({"jsonrpc":"2.0","method":"notifications/initialized"})").isEmpty());
        QCOMPARE(request("tools/list")["result"].toObject()["tools"].toArray().size(), 5);
        QVERIFY(call("wp_do", { { "script", 2 } }).contains("error"));
        QVERIFY(call("wp_see", { { "count", 2.5 } }).contains("error"));
        QVERIFY(
            call("wp_do", { { "script", "P 1 2 3" } })["result"].toObject()["isError"].toBool());
        QVERIFY(call("wp_do", { { "script", "run file.save" } })["result"]
                .toObject()["isError"]
                .toBool());
        const auto rev = text(call("wp_get")).section(' ', 5, 5);
        QVERIFY2(rev.startsWith('r'), qPrintable(text(call("wp_get"))));
        const QString script = "ly+ Ink\nP 100 100 300 400\n> 350 0";
        const auto ok = text(call("wp_do", { { "script", script }, { "rev", rev } }));
        QVERIFY2(ok.startsWith("ok 2 L") && ok.size() < 80, qPrintable(ok));
        QVERIFY(text(call("wp_do", { { "script", script }, { "rev", rev } })).startsWith("stale revision"));
        QCOMPARE(doc.undoStack()->count(), 1);
        QVERIFY(text(call("wp_log")).endsWith(script));
        QVERIFY(text(call("wp_get", { { "what", "layers" } })).contains("Ink"));
        QVERIFY(text(call("wp_help")).contains("dx dy"));
        auto see = call("wp_see", { { "frame", 1 }, { "count", 2 }, { "size", 128 } });
        auto content = see["result"].toObject()["content"].toArray().last().toObject();
        auto image
            = QImage::fromData(QByteArray::fromBase64(content["data"].toString().toLatin1()));
        QCOMPARE(image.width(), 256);
        QVERIFY(image.copy(0, 0, 128, image.height()) != image.copy(128, 0, 128, image.height()));
        QCOMPARE(doc.currentFrame(), 1);
        doc.undoStack()->undo();
        QCOMPARE(doc.scene().layersInOrder().size(), 1);
        QVERIFY(text(call("wp_do", { { "script", "def dot\ncol #112233\nO 100 100 200 200" } }))
                .startsWith("ok"));
        QVERIFY(text(call("wp_do", { { "script", "seq pair dot,dot" } })).startsWith("ok"));
        QVERIFY(text(call("wp_do", { { "script", "ly+ Points\nfr 1\ncycle pair 2 0 0 100 0" } }))
                .startsWith("ok"));
        QVERIFY(text(call("wp_log", { { "find", "pair" } })).contains("seq pair"));
        QVERIFY(text(call("wp_get", { { "what", "context" } })).contains("2 definitions"));
        auto crop = call("wp_see",
            { { "frame", 1 }, { "size", 128 }, { "region", "100 100 100 100" }, { "grid", 3 } });
        auto data
            = crop["result"].toObject()["content"].toArray().last().toObject()["data"].toString();
        auto patch = QImage::fromData(QByteArray::fromBase64(data.toLatin1()));
        QCOMPARE(patch.width(), 128);
        QCOMPARE(patch.pixelColor(64, 36), QColor("#112233"));
        QVERIFY(call("wp_see", { { "region", "0 50 1000 1000" } })["result"]
                .toObject()["isError"]
                .toBool());
    }
};

QTEST_MAIN(TestMcp)
#include "tst_agent_mcp.moc"
