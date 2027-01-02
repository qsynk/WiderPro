// The stdio adapter has no access to the scene. All edits run on the app's GUI thread.
#include "../src/agent/LocalName.h"

#include <QCoreApplication>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalSocket>
#include <QProcess>
#include <QRegularExpression>
#include <QThread>

#include <iostream>
#include <string>

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    // Without a name: the WiderPro of this user, which is started when it does
    // not run yet.
    const bool usual = app.arguments().size() < 2;
    const auto endpoint = usual ? wp::agent::localName() : app.arguments().value(1);
    if (!QRegularExpression("^[A-Za-z0-9_-]{8,64}$").match(endpoint).hasMatch()) {
        std::cerr << "Usage: widerpro-mcp [NAME] (see Window > MCP Settings)\n";
        return 2;
    }
    QLocalSocket socket;
    const auto connected = [&](int ms) {
        socket.abort();
        socket.connectToServer("widerpro-" + endpoint);
        return socket.waitForConnected(ms);
    };
    const auto reach = [&]() {
        if (connected(usual ? 800 : 5000))
            return true;
        const QDir here(QCoreApplication::applicationDirPath());
#ifdef Q_OS_WIN
        const QString program = here.filePath("WiderPro.exe");
#else
        const QString program = here.filePath("WiderPro");
#endif
        if (!usual || !QFileInfo::exists(program)
            || !QProcess::startDetached(program, { "--mcp", endpoint }))
            return false;
        for (int i = 0; i < 60; ++i) {
            QThread::msleep(500);
            if (connected(500))
                return true;
        }
        return false;
    };
    // The app can be busy for a long time (a big batch, an open dialog).
    // Leaving then would lose the reply to an edit that still happens.
    const auto send = [&](const QByteArray &bytes) {
        if (socket.state() != QLocalSocket::ConnectedState || socket.write(bytes + '\n') < 0)
            return false;
        while (socket.bytesToWrite())
            if (!socket.waitForBytesWritten(5000) && socket.state() != QLocalSocket::ConnectedState)
                return false;
        return true;
    };
    const auto answer = [&]() {
        while (!socket.canReadLine())
            if (!socket.waitForReadyRead(60000) && socket.state() != QLocalSocket::ConnectedState)
                return QByteArray();
        return socket.readLine();
    };
    if (!reach()) {
        std::cerr << "Cannot connect to WiderPro. Is the switch in Window > Connected Apps on?\n";
        return 1;
    }
    std::string line;
    QByteArray hello; // To introduce the client again after WiderPro was closed
    while (std::getline(std::cin, line)) {
        if (line.empty())
            continue;
        if (line.size() >= 8 * 1024 * 1024)
            return 2;
        const auto bytes = QByteArray::fromStdString(line);
        const auto msg = QJsonDocument::fromJson(bytes).object();
        const bool notice = !msg.contains("id") && msg.value("jsonrpc") == "2.0"
            && !msg.value("method").toString().isEmpty();
        if (msg.value("method") == "initialize")
            hello = bytes;
        socket.waitForReadyRead(0); // Notices that the other side has gone
        if (socket.state() != QLocalSocket::ConnectedState) {
            if (!usual || !reach())
                return 1;
            if (!hello.isEmpty() && hello != bytes && (!send(hello) || answer().isEmpty()))
                return 1;
        }
        if (!send(bytes))
            return 1;
        if (notice)
            continue;
        const auto reply = answer();
        if (reply.isEmpty())
            return 1; // Nobody knows whether it was done, so it is not sent again
        std::cout << reply.toStdString() << std::flush;
    }
    return 0;
}
