// The stdio adapter has no access to the scene. All edits run on the app's GUI thread.
#include <QCoreApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalSocket>
#include <QRegularExpression>

#include <iostream>
#include <string>

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    const auto endpoint = app.arguments().value(1);
    if (!QRegularExpression("^[A-Za-z0-9_-]{8,64}$").match(endpoint).hasMatch()) {
        std::cerr << "Usage: widerpro-mcp NAME (see Window > MCP Settings)\n";
        return 2;
    }
    QLocalSocket socket;
    socket.connectToServer("widerpro-" + endpoint);
    if (!socket.waitForConnected(5000)) {
        std::cerr << "Cannot connect to WiderPro\n";
        return 1;
    }
    std::string line;
    while (std::getline(std::cin, line)) {
        if (line.empty())
            continue;
        if (line.size() >= 512 * 1024)
            return 2;
        const auto bytes = QByteArray::fromStdString(line);
        const auto msg = QJsonDocument::fromJson(bytes).object();
        if (socket.write(bytes + '\n') < 0)
            return 1;
        // The app can be busy for a long time (a big batch, an open dialog).
        // Leaving then would lose the reply to an edit that still happens.
        while (socket.bytesToWrite())
            if (!socket.waitForBytesWritten(5000) && socket.state() != QLocalSocket::ConnectedState)
                return 1;
        if (!msg.contains("id") && msg.value("jsonrpc") == "2.0"
            && !msg.value("method").toString().isEmpty())
            continue;
        while (!socket.canReadLine())
            if (!socket.waitForReadyRead(60000) && socket.state() != QLocalSocket::ConnectedState)
                return 1;
        std::cout << socket.readLine().toStdString() << std::flush;
    }
    return 0;
}
