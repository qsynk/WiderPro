#include "agent/Mcp.h"

#include "app/CommandRegistry.h"
#include "core/Document.h"

#include <QLocalServer>
#include <QLocalSocket>
#include <QMainWindow>
#include <QApplication>
#include <QClipboard>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QPlainTextEdit>
#include <QTimer>
#include <QVBoxLayout>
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

    QString endpoint;
    bool connected() const { return m_client != nullptr; }

    void disable()
    {
        if (!isListening())
            return;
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

Listener *listener(const AppContext &ctx)
{
    return static_cast<Listener *>(ctx.window->findChild<QLocalServer *>(listenerObjectName));
}

QString clientConfig(const QString &name)
{
    const QDir dir(QCoreApplication::applicationDirPath());
    QString command = dir.filePath("widerpro-mcp");
    QJsonArray args;
#ifdef Q_OS_WIN
    command += ".exe";
#endif
#ifdef Q_OS_LINUX
    // The AppImage mount is temporary. Launch the original image in helper mode.
    const QString image = qEnvironmentVariable("APPIMAGE");
    if (!image.isEmpty() && !qEnvironmentVariableIsEmpty("APPDIR")
        && QCoreApplication::applicationFilePath().startsWith(
            qEnvironmentVariable("APPDIR") + "/usr/bin/")) {
        command = image;
        args.append("--mcp-stdio");
    }
#endif
    if (!QFileInfo(command).isExecutable())
        return {};
    args.append(name);
    const QJsonObject client { { "command", QDir::toNativeSeparators(command) }, { "args", args } };
    const QJsonObject servers { { "widerpro", client } };
    return QString::fromUtf8(QJsonDocument(QJsonObject { { "mcpServers", servers } }).toJson());
}

void settings(const AppContext &ctx)
{
    if (!ctx.window || !ctx.doc)
        return;
    if (auto *open = ctx.window->findChild<QDialog *>("mcpSettings")) {
        open->raise();
        open->activateWindow();
        return;
    }
    auto *dialog = new QDialog(ctx.window);
    dialog->setObjectName("mcpSettings");
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(QObject::tr("MCP Settings"));
    dialog->resize(530, 410);
    auto *layout = new QVBoxLayout(dialog);
    auto *status = new QLabel(dialog);
    status->setObjectName("mcpStatus");
    layout->addWidget(status);
    auto *info = new QLabel(QObject::tr(
        "A local client can read images and edit this project. Only connect a trusted client. "
        "Access ends when you stop it, change projects or quit WiderPro."), dialog);
    info->setWordWrap(true);
    layout->addWidget(info);
    auto *config = new QPlainTextEdit(dialog);
    config->setObjectName("mcpConfig");
    config->setReadOnly(true);
    config->setPlaceholderText(QObject::tr("Start local access to generate a client configuration."));
    layout->addWidget(config);
    auto *hint = new QLabel(QObject::tr(
        "Use stdio in your MCP client. No network port is required. Each start creates a new name."), dialog);
    hint->setWordWrap(true);
    layout->addWidget(hint);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, dialog);
    auto *toggle = buttons->addButton(QObject::tr("Start local access"), QDialogButtonBox::ActionRole);
    toggle->setObjectName("mcpToggle");
    auto *copy = buttons->addButton(QObject::tr("Copy configuration"), QDialogButtonBox::ActionRole);
    copy->setObjectName("mcpCopy");
    layout->addWidget(buttons);
    QObject::connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::close);
    auto refresh = [=] {
        auto *server = listener(ctx);
        status->setText(!server ? QObject::tr("Local MCP is off")
                : server->connected() ? QObject::tr("Local MCP connected")
                                      : QObject::tr("Listening for one local client"));
        toggle->setText(server ? QObject::tr("Stop access") : QObject::tr("Start local access"));
        const auto name = server ? server->endpoint : QString();
        if (name != config->property("endpoint").toString()) {
            config->setProperty("endpoint", name);
            config->setPlainText(server ? clientConfig(name) : QString());
            copy->setText(QObject::tr("Copy configuration"));
            if (server && config->toPlainText().isEmpty())
                config->setPlaceholderText(QObject::tr("Helper missing. Run widerpro-mcp with argument %1").arg(name));
            else
                config->setPlaceholderText(QObject::tr("Start local access to generate a client configuration."));
        }
        copy->setEnabled(!config->toPlainText().isEmpty());
    };
    QObject::connect(toggle, &QPushButton::clicked, dialog, [=] {
        if (auto *server = listener(ctx))
            server->disable();
        else if (!listen(ctx, QUuid::createUuid().toString(QUuid::Id128))) {
            hint->setText(QObject::tr("Cannot open a local connection. Check system permissions."));
            return;
        }
        refresh();
    });
    QObject::connect(copy, &QPushButton::clicked, dialog, [=] {
        refresh();
        if (copy->isEnabled()) {
            QApplication::clipboard()->setText(config->toPlainText());
            copy->setText(QObject::tr("Copied"));
        }
    });
    auto *timer = new QTimer(dialog);
    QObject::connect(timer, &QTimer::timeout, dialog, refresh);
    timer->start(400);
    refresh();
    dialog->show();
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
    server->endpoint = endpoint;
    server->showIndicator();
    return true;
}

WP_REGISTER_COMMAND({ "window.mcp", QT_TRANSLATE_NOOP("wp::Commands", "MCP Settings..."),
    "Window", 850, {}, settings })

} // namespace wp::agent
