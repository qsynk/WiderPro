#include "agent/Mcp.h"

#include "app/CommandRegistry.h"
#include "core/Document.h"

#include <QLocalServer>
#include <QLocalSocket>
#include <QMainWindow>
#include <QMessageBox>
#include <QPushButton>
#include <QPointer>
#include <QRegularExpression>
#include <QStatusBar>
#include <QUuid>

#include <memory>

namespace wp::agent {
namespace {

constexpr int maxLine = 512 * 1024;
constexpr auto listenerObjectName = "widerproMcpListener";

class Listener final : public QLocalServer {
public:
    explicit Listener(const AppContext &ctx)
        : QLocalServer(ctx.window)
        , m_ctx(ctx)
    {
        setObjectName(listenerObjectName);
        setSocketOptions(QLocalServer::UserAccessOption);
        connect(this, &QLocalServer::newConnection, this, &Listener::acceptClient);
        connect(ctx.doc, &Document::documentReset, this, &Listener::disable);
    }

    void showIndicator()
    {
        m_stop = new QPushButton(tr("MCP listening · Stop"), m_ctx.window);
        m_ctx.window->statusBar()->addPermanentWidget(m_stop);
        connect(m_stop, &QPushButton::clicked, this, &Listener::disable);
    }

    void disable()
    {
        close();
        if (m_client)
            m_client->abort();
        if (m_stop)
            m_stop->deleteLater();
        setObjectName({});
        deleteLater();
    }

private:
    void acceptClient()
    {
        while (hasPendingConnections()) {
            auto *socket = nextPendingConnection();
            if (m_client) {
                socket->abort();
                socket->deleteLater();
                continue;
            }
            m_client = socket;
            socket->setReadBufferSize(maxLine + 1);
            m_session = std::make_shared<McpSession>(m_ctx);
            m_stop->setText(tr("MCP connected · Stop"));
            connect(socket, &QLocalSocket::disconnected, this, [this, socket] {
                m_client = nullptr;
                m_session.reset();
                socket->deleteLater();
                m_stop->setText(tr("MCP listening · Stop"));
            });
            connect(socket, &QLocalSocket::readyRead, this, &Listener::readRequest);
            readRequest();
        }
    }

    void readRequest()
    {
        if (!m_client || !isListening() || m_busy)
            return;
        if (!m_client->canReadLine()) {
            if (m_client->bytesAvailable() > maxLine)
                m_client->abort();
            return;
        }
        const auto line = m_client->readLine();
        if (line.size() > maxLine || m_client->bytesToWrite() > 8 * 1024 * 1024) {
            m_client->abort();
            return;
        }
        // A tool may enter a nested dialog loop. A disconnect during that
        // loop must neither destroy the active session nor leak its reply.
        QPointer<Listener> guard(this);
        auto session = m_session;
        m_busy = true;
        const auto reply = session->receive(line);
        if (!guard)
            return;
        m_busy = false;
        if (m_client && session == m_session && !reply.isEmpty())
            m_client->write(reply);
        // Yield between batches so paint, Stop and other UI events run.
        if (m_client && m_client->bytesAvailable())
            QMetaObject::invokeMethod(this, &Listener::readRequest, Qt::QueuedConnection);
    }

    bool m_busy = false;
    AppContext m_ctx;
    QPushButton *m_stop = nullptr;
    QLocalSocket *m_client = nullptr;
    std::shared_ptr<McpSession> m_session;
};

void toggle(const AppContext &ctx)
{
    if (!ctx.window || !ctx.doc)
        return;
    if (auto *server = ctx.window->findChild<QLocalServer *>(listenerObjectName)) {
        static_cast<Listener *>(server)->disable();
        return;
    }
    const auto endpoint = QUuid::createUuid().toString(QUuid::Id128);
    if (QMessageBox::question(ctx.window, QObject::tr("Enable local MCP control?"),
            QObject::tr("A local client with this connection name can read the scene, request "
                        "images, edit art and layers, use tools and undo edits. Run widerpro-mcp with this argument:\n\n%1\n\n"
                        "Use the status bar to stop access.").arg(endpoint),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No) == QMessageBox::Yes
        && !listen(ctx, endpoint))
        QMessageBox::warning(ctx.window, QObject::tr("MCP"), QObject::tr("Cannot open local connection."));
}

} // namespace

bool listen(const AppContext &ctx, const QString &endpoint)
{
    static const QRegularExpression valid("^[A-Za-z0-9_-]{8,64}$");
    if (!ctx.window || !ctx.doc || !valid.match(endpoint).hasMatch()
        || ctx.window->findChild<QLocalServer *>(listenerObjectName))
        return false;
    auto *server = new Listener(ctx);
    if (!server->listen("widerpro-" + endpoint)) {
        delete server;
        return false;
    }
    server->showIndicator();
    return true;
}

WP_REGISTER_COMMAND({ "window.mcp", QT_TRANSLATE_NOOP("wp::Commands", "Local MCP Control..."),
    "Window", 850, {}, toggle })

} // namespace wp::agent
