#include "agent/Mcp.h"
#include "agent/HttpServer.h"
#include "app/Preferences.h"
#include "app/StatusTask.h"
#include "agent/Output.h"

#include "app/CommandRegistry.h"
#include "core/Document.h"

#include <QLocalServer>
#include <QLocalSocket>
#include <QMainWindow>
#include <QApplication>
#include <QClipboard>
#include <QCheckBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QSpinBox>
#include <QTabWidget>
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
    }

    void showIndicator()
    {
        m_stop = new QPushButton(tr("MCP listening · Stop"), m_ctx.window);
        wp::showIndicator(m_ctx.window, m_stop);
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
                m_busy = false;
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
        // The answer may come later: long work is done in slices so that the
        // window stays usable. A tool may also enter a nested dialog loop. A
        // disconnect meanwhile must neither destroy the session in the middle
        // of its work nor leak its reply.
        QPointer<Listener> guard(this);
        auto session = m_session;
        m_busy = true;
        session->receive(line, [this, guard, session = std::weak_ptr(session)](const QByteArray &reply) {
            if (!guard)
                return;
            m_busy = false;
            if (m_client && m_session && session.lock() == m_session && !reply.isEmpty())
                m_client->write(reply);
            // Yield between batches so paint, Stop and other UI events run.
            if (m_client && m_client->bytesAvailable())
                QMetaObject::invokeMethod(this, &Listener::readRequest, Qt::QueuedConnection);
        });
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

QWidget *httpPage(const AppContext &ctx, QTabWidget *tabs)
{
    auto *page = new QWidget(tabs);
    auto *layout = new QVBoxLayout(page);
    auto *portRow = new QHBoxLayout;
    auto *port = new QSpinBox(page);
    port->setObjectName("httpPort");
    port->setRange(0, 65535);
    port->setSpecialValueText(QObject::tr("Automatic"));
    port->setValue(Preferences::instance()->value("mcp/httpPort", 0).toInt());
    portRow->addWidget(new QLabel(QObject::tr("Preferred port"), page));
    portRow->addWidget(port);
    portRow->addStretch();
    auto *toggle = new QPushButton(page);
    toggle->setObjectName("httpToggle");
    toggle->setAutoDefault(false);
    portRow->addWidget(toggle);
    layout->addLayout(portRow);

    auto *status = new QLabel(page);
    status->setObjectName("httpStatus");
    status->setWordWrap(true);
    status->setTextFormat(Qt::PlainText);
    layout->addWidget(status);
    auto *row = new QHBoxLayout;
    auto *url = new QLineEdit(page);
    url->setReadOnly(true);
    url->setObjectName("httpUrl");
    url->setPlaceholderText(QObject::tr("The local URL appears here after startup"));
    row->addWidget(url);
    auto *copyUrl = new QPushButton(QObject::tr("Copy URL"), page);
    copyUrl->setObjectName("httpCopyUrl");
    row->addWidget(copyUrl);
    layout->addLayout(row);
    auto *help = new QLabel(QObject::tr(
        "Choose Streamable HTTP in your client on this computer. Use the URL above and "
        "the bearer token, or copy the JSON configuration. Both the token and JSON are "
        "private."), page);
    help->setWordWrap(true);
    layout->addWidget(help);
    auto *keep = new QCheckBox(QObject::tr("Use the same key at every start (it is stored in the settings)"), page);
    keep->setObjectName("httpKeepKey");
    keep->setChecked(Preferences::instance()->value("mcp/keepKey", false).toBool());
    QObject::connect(keep, &QCheckBox::toggled, page, [](bool on) {
        Preferences::instance()->setValue("mcp/keepKey", on);
        if (!on)
            Preferences::instance()->setValue("mcp/key", QVariant());
    });
    layout->addWidget(keep);
    auto *actions = new QHBoxLayout;
    auto *copyToken = new QPushButton(QObject::tr("Copy bearer token"), page);
    copyToken->setObjectName("httpCopyToken");
    auto *copyJson = new QPushButton(QObject::tr("Copy configuration"), page);
    copyJson->setObjectName("httpCopyJson");
    actions->addWidget(copyToken);
    actions->addWidget(copyJson);
    layout->addLayout(actions);
    auto *feedback = new QLabel(page);
    feedback->setTextFormat(Qt::PlainText);
    feedback->setWordWrap(true);
    layout->addWidget(feedback);
    layout->addStretch();

    auto refresh = [=] {
        const auto info = http::status(ctx.doc);
        const bool on = info.running;
        if (url->text() != info.url) {
            url->setText(info.url);
            feedback->clear();
        }
        port->setEnabled(!on);
        toggle->setText(on ? QObject::tr("Stop HTTP") : QObject::tr("Start HTTP"));
        copyUrl->setEnabled(on);
        copyToken->setEnabled(on);
        copyJson->setEnabled(on);
        if (on && info.usedFallback)
            status->setText(QObject::tr("Port %1 was unavailable. Listening on port %2 instead.")
                                .arg(info.requestedPort).arg(info.port));
        else if (on)
            status->setText(QObject::tr("Listening only on this computer, port %1.").arg(info.port));
        else
            status->setText(QObject::tr("HTTP is off. If the preferred port is busy, "
                                        "WiderPro will choose a free port."));
    };
    QObject::connect(toggle, &QPushButton::clicked, page, [=] {
        feedback->clear();
        // A status-bar stop or project reset may predate the next UI refresh.
        // A click on a stale Stop button must never re-enable access.
        if (!port->isEnabled() || http::status(ctx.doc).running) {
            http::stop(ctx.doc);
        } else {
            const auto info = http::start(ctx, quint16(port->value()));
            if (!info.running)
                feedback->setText(info.error);
            else
                Preferences::instance()->setValue("mcp/httpPort", port->value());
        }
        refresh();
    });
    auto copy = [=](const QString &text, const QString &notice) {
        if (!text.isEmpty()) {
            QApplication::clipboard()->setText(text);
            feedback->setText(notice);
        }
    };
    QObject::connect(copyUrl, &QPushButton::clicked, page, [=] {
        copy(http::status(ctx.doc).url, QObject::tr("URL copied."));
    });
    QObject::connect(copyToken, &QPushButton::clicked, page, [=] {
        copy(http::bearerToken(ctx.doc), QObject::tr("Bearer token copied. Keep it private."));
    });
    QObject::connect(copyJson, &QPushButton::clicked, page, [=] {
        const auto config = http::clientConfiguration(ctx.doc);
        if (!config.isEmpty())
            copy(QString::fromUtf8(QJsonDocument(config).toJson()),
                QObject::tr("Configuration copied with the private bearer token."));
    });
    auto *timer = new QTimer(page);
    QObject::connect(timer, &QTimer::timeout, page, refresh);
    timer->start(400);
    refresh();
    return page;
}

QWidget *filesPage(QTabWidget *tabs)
{
    auto *page = new QWidget(tabs);
    auto *layout = new QVBoxLayout(page);
    auto *allow = new QCheckBox(QObject::tr("The client may save pictures and copies of the project"), page);
    allow->setObjectName("mcpFiles");
    allow->setChecked(Preferences::instance()->value("mcp/files", true).toBool());
    layout->addWidget(allow);
    auto *row = new QHBoxLayout;
    auto *folder = new QLineEdit(filesFolder(), page);
    folder->setObjectName("mcpFolder");
    folder->setReadOnly(true);
    auto *choose = new QPushButton(QObject::tr("Choose..."), page);
    row->addWidget(folder);
    row->addWidget(choose);
    layout->addLayout(row);
    auto *info = new QLabel(QObject::tr(
        "Only this folder is used. The client can also read pictures that lie in it, to draw after them. "
        "Files that exist are never replaced or deleted."), page);
    info->setWordWrap(true);
    layout->addWidget(info);
    layout->addStretch();
    const auto refresh = [=]() {
        folder->setText(filesFolder());
        folder->setEnabled(allow->isChecked());
        choose->setEnabled(allow->isChecked());
    };
    QObject::connect(allow, &QCheckBox::toggled, page, [=](bool on) {
        Preferences::instance()->setValue("mcp/files", on);
        refresh();
    });
    QObject::connect(choose, &QPushButton::clicked, page, [=]() {
        const QString path = QFileDialog::getExistingDirectory(page, QObject::tr("Folder for MCP Files"), filesFolder());
        if (!path.isEmpty())
            setFilesFolder(path);
        refresh();
    });
    refresh();
    return page;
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
    dialog->resize(560, 490);
    auto *layout = new QVBoxLayout(dialog);
    auto *status = new QLabel(dialog);
    status->setObjectName("mcpStatus");
    auto *info = new QLabel(QObject::tr(
        "A local client can read images and edit this project. Only connect a trusted client. "
        "It keeps access when you open another project. Stop ends it, and so does closing WiderPro."), dialog);
    info->setWordWrap(true);
    layout->addWidget(info);
    auto *tabs = new QTabWidget(dialog);
    layout->addWidget(tabs);
    auto *stdioPage = new QWidget(tabs);
    auto *stdio = new QVBoxLayout(stdioPage);
    tabs->addTab(stdioPage, QObject::tr("Local helper (stdio)"));
    tabs->addTab(httpPage(ctx, tabs), QObject::tr("HTTP"));
    tabs->addTab(filesPage(tabs), QObject::tr("Files"));
    if (http::status(ctx.doc).running && !listener(ctx))
        tabs->setCurrentIndex(1);
    stdio->addWidget(status);
    auto *config = new QPlainTextEdit(dialog);
    config->setObjectName("mcpConfig");
    config->setReadOnly(true);
    config->setPlaceholderText(QObject::tr("Start local access to generate a client configuration."));
    stdio->addWidget(config);
    auto *hint = new QLabel(QObject::tr(
        "Use stdio in your MCP client. No network port is required. Each start creates a new name."), dialog);
    hint->setWordWrap(true);
    stdio->addWidget(hint);
    auto *buttons = new QDialogButtonBox(stdioPage);
    auto *toggle = buttons->addButton(QObject::tr("Start local access"), QDialogButtonBox::ActionRole);
    toggle->setObjectName("mcpToggle");
    auto *copy = buttons->addButton(QObject::tr("Copy configuration"), QDialogButtonBox::ActionRole);
    copy->setObjectName("mcpCopy");
    stdio->addWidget(buttons);
    auto *close = new QDialogButtonBox(QDialogButtonBox::Close, dialog);
    layout->addWidget(close);
    QObject::connect(close, &QDialogButtonBox::rejected, dialog, &QDialog::close);
    auto refresh = [=] {
        auto *server = listener(ctx);
        status->setText(!server ? QObject::tr("Stdio is off")
                : server->connected() ? QObject::tr("Stdio connected")
                                      : QObject::tr("Listening for one local client"));
        toggle->setText(server ? QObject::tr("Stop stdio") : QObject::tr("Start local access"));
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
        else if (!config->property("endpoint").toString().isEmpty()) {
            refresh();
            return;
        } else if (!listen(ctx, QUuid::createUuid().toString(QUuid::Id128))) {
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
