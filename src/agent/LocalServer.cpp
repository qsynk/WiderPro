#include "agent/Connections.h"
#include "agent/Mcp.h"
#include "core/Document.h"

#include <QHash>
#include <QLocalServer>
#include <QLocalSocket>
#include <QMainWindow>
#include <QPointer>
#include <QRegularExpression>

#include <memory>

namespace wp::agent {
namespace {

    constexpr qint64 maxLine = 8 * 1024 * 1024;
    constexpr int kMostClients = 8;

    // The clients that start the helper program. Each has a session of its own;
    // the document takes their scripts one after the other.
    class Listener final : public QLocalServer {
    public:
        explicit Listener(const AppContext &ctx)
            : QLocalServer(ctx.window)
            , m_ctx(ctx)
        {
            setSocketOptions(QLocalServer::UserAccessOption);
            connect(this, &QLocalServer::newConnection, this, &Listener::acceptClients);
        }

    private:
        struct Client {
            std::shared_ptr<McpSession> session;
            bool busy = false;
        };

        void acceptClients()
        {
            while (hasPendingConnections()) {
                auto *socket = nextPendingConnection();
                if (m_clients.size() >= kMostClients) {
                    socket->abort();
                    socket->deleteLater();
                    continue;
                }
                socket->setReadBufferSize(maxLine + 1);
                m_clients.insert(socket, { std::make_shared<McpSession>(m_ctx) });
                connect(socket, &QLocalSocket::disconnected, this, [this, socket] {
                    if (const auto it = m_clients.constFind(socket); it != m_clients.constEnd()) {
                        const auto session = it->session;
                        session->leave();
                    }
                    m_clients.remove(socket);
                    socket->deleteLater();
                });
                connect(socket, &QLocalSocket::readyRead, this, [this, socket] { read(socket); });
                read(socket);
            }
        }

        void read(QLocalSocket *socket)
        {
            const auto client = m_clients.find(socket);
            if (client == m_clients.end() || client->busy || !isListening())
                return;
            if (!socket->canReadLine()) {
                if (socket->bytesAvailable() > maxLine)
                    socket->abort();
                return;
            }
            const auto line = socket->readLine();
            if (line.size() > maxLine || socket->bytesToWrite() > 8 * 1024 * 1024) {
                socket->abort();
                return;
            }
            // The answer may come later: long work is done in slices so that
            // the window stays usable, and a tool may enter a nested event loop.
            // The session is held until then, and its reply goes nowhere when
            // the client has left meanwhile.
            client->busy = true;
            client->session->receive(line,
                [this, alive = QPointer<Listener>(this), peer = QPointer<QLocalSocket>(socket),
                    session = client->session](const QByteArray &reply) {
                    if (!alive || !peer)
                        return;
                    const auto it = m_clients.find(peer);
                    if (it == m_clients.end())
                        return;
                    it->busy = false;
                    if (!reply.isEmpty())
                        peer->write(reply);
                    // Painting and input come between two requests.
                    if (peer->bytesAvailable())
                        QMetaObject::invokeMethod(
                            this, [this, peer] { if (peer) read(peer); }, Qt::QueuedConnection);
                });
        }

        AppContext m_ctx;
        QHash<QLocalSocket *, Client> m_clients;
    };

    QString nameOf(const QString &endpoint) { return QStringLiteral("wpMcpListener-") + endpoint; }

} // namespace

bool listen(const AppContext &ctx, const QString &endpoint)
{
    static const QRegularExpression valid("^[A-Za-z0-9_-]{8,64}$");
    if (!ctx.window || !ctx.doc || !valid.match(endpoint).hasMatch()
        || ctx.window->findChild<QLocalServer *>(nameOf(endpoint)))
        return false;
    auto server = std::make_unique<Listener>(ctx);
    if (!server->listen("widerpro-" + endpoint)) {
        // Left over from a program that crashed? Then nobody answers there.
        QLocalSocket probe;
        probe.connectToServer("widerpro-" + endpoint);
        if (probe.waitForConnected(200))
            return false; // Another window of WiderPro
        QLocalServer::removeServer("widerpro-" + endpoint);
        if (!server->listen("widerpro-" + endpoint))
            return false;
    }
    server.release()->setObjectName(nameOf(endpoint));
    return true;
}

void stopListening(const AppContext &ctx, const QString &endpoint)
{
    if (auto *server = ctx.window ? ctx.window->findChild<QLocalServer *>(nameOf(endpoint)) : nullptr) {
        server->close();
        for (auto *socket : server->findChildren<QLocalSocket *>())
            socket->abort();
        server->setObjectName({});
        server->deleteLater();
    }
}

} // namespace wp::agent
