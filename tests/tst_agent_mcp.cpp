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
#include <QCheckBox>
#include <QComboBox>
#include <QFormLayout>
#include <QLineEdit>
#include <QProcess>
#include <QSpinBox>
#include <QTimer>
#include <QtNetwork/QNetworkProxy>
#include <QtNetwork/QTcpSocket>

#include <memory>
#include <vector>

using namespace wp;

class TestMcp : public QObject {
    Q_OBJECT
private slots:
    void helperFindsTheUsualConnection()
    {
        Document doc;
        QMainWindow window;
        AppContext ctx { &doc };
        ctx.window = &window;
        const QString name = "test-" + QString::number(QCoreApplication::applicationPid()) + "-abcdef";
        QVERIFY(agent::listen(ctx, name));
        QVERIFY(!agent::listen(ctx, name));
        const QString helper = QCoreApplication::applicationDirPath() + "/widerpro-mcp";
        // Two clients at the same time, each with a session of its own.
        QProcess one, two;
        for (QProcess *p : { &one, &two }) {
            p->start(helper, { name });
            QVERIFY(p->waitForStarted());
            p->write("{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"initialize\"}\n");
        }
        for (QProcess *p : { &one, &two }) {
            QTRY_VERIFY_WITH_TIMEOUT(p->canReadLine(), 8000);
            QVERIFY(p->readLine().contains("WiderPro"));
        }
        agent::stopListening(ctx, name);
        for (QProcess *p : { &one, &two }) {
            p->write("{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"ping\"}\n");
            QTRY_COMPARE_WITH_TIMEOUT(p->state(), QProcess::NotRunning, 8000); // A name of its own is not looked for again
        }
        QVERIFY(agent::listen(ctx, name));
    }

    void dialogsCanBeAnswered()
    {
        Document doc;
        QMainWindow window;
        window.show();
        AppContext ctx { &doc };
        ctx.window = &window;
        agent::McpSession session(ctx);
        const auto run = [&](const QString &line) {
            return session.call("wp_do", { { "script", line } })["content"].toArray().first().toObject()["text"].toString();
        };
        QCOMPARE(run("win"), "no window is open");
        QDialog d(&window);
        d.setWindowTitle("Resize");
        QFormLayout form(&d);
        auto *name = new QLineEdit("a");
        auto *size = new QSpinBox;
        size->setRange(1, 50);
        auto *keep = new QCheckBox("Keep &proportions");
        auto *kind = new QComboBox;
        kind->addItems({ "Soft", "Hard" });
        auto *ok = new QPushButton("&Apply");
        form.addRow("Name", name);
        form.addRow("Size", size);
        form.addRow("Kind", kind);
        form.addRow(keep);
        form.addRow(ok);
        connect(ok, &QPushButton::clicked, &d, &QDialog::accept);
        QString said, far, busy;
        QTimer::singleShot(50, &d, [&]() {
            said = run("win");
            busy = run("ly+ A vec\nP 1 1 9 9");
            run("win 1 Maple leaf");
            far = run("win 2 90");
            run("win 2 30");
            run("win 3 Hard");
            run("win 4 on");
            run("win apply");
        });
        QCOMPARE(d.exec(), int(QDialog::Accepted));
        QVERIFY2(said.contains("window \"Resize\"") && said.contains("1 Name = a") && said.contains("2 Size = 1 (1..50)")
                && said.contains("3 Kind = Soft {Soft|Hard}") && said.contains("4 [ ] Keep proportions") && said.contains("5 button Apply"),
            qPrintable(said));
        QVERIFY(busy.startsWith("busy") && busy.contains("win"));
        QVERIFY(far.contains("does not fit"));
        QCOMPARE(name->text(), "Maple leaf");
        QCOMPARE(size->value(), 30);
        QCOMPARE(kind->currentText(), "Hard");
        QVERIFY(keep->isChecked());

        // Agreement and access are for the person.
        QDialog own(&window);
        own.setProperty("wpPersonOnly", true);
        QTimer::singleShot(50, &own, [&]() {
            said = run("win close");
            own.reject();
        });
        own.exec();
        QVERIFY(said.contains("for the user alone"));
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
