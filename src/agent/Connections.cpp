#include "agent/Connections.h"

#include "agent/HttpServer.h"
#include "agent/LocalName.h"
#include "agent/Mcp.h"
#include "agent/OAuth.h"
#include "agent/Output.h"
#include "agent/Tunnel.h"
#include "app/CommandRegistry.h"
#include "app/Preferences.h"
#include "app/StatusTask.h"
#include "app/Theme.h"
#include "core/Document.h"
#include "widgets/kit/Kit.h"

#include <QApplication>
#include <QClipboard>
#include <QDialog>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QMainWindow>
#include <QPushButton>
#include <QScrollArea>
#include <QSpinBox>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

namespace wp::agent {

namespace {

    constexpr auto kOn = "mcp/on", kPublicOn = "mcp/public", kPort = "mcp/httpPort", kNeedsKey = "mcp/needsKey",
                   kSignIns = "mcp/signIns", kHost = "mcp/ownHost", kToken = "mcp/ownToken";
    constexpr quint16 kPublicPort = http::kDefaultPort + 50; // What an own tunnel points to

    Preferences &prefs() { return *Preferences::instance(); }

    // The helper beside the program; in an AppImage the image itself stands in.
    std::pair<QString, QStringList> helper()
    {
        if (const QString image = qEnvironmentVariable("APPIMAGE"); !image.isEmpty())
            return { image, { "--mcp-stdio", localName() } };
#ifdef Q_OS_WIN
        const QString name = QStringLiteral("widerpro-mcp.exe");
#else
        const QString name = QStringLiteral("widerpro-mcp");
#endif
        const QString path = QDir(QCoreApplication::applicationDirPath()).filePath(name);
        return { QFileInfo::exists(path) ? QDir::toNativeSeparators(path) : QString(), {} };
    }

} // namespace

Connections *Connections::of(const AppContext &ctx)
{
    if (!ctx.window || !ctx.doc)
        return nullptr;
    if (auto *known = ctx.window->findChild<QObject *>(QStringLiteral("wpConnections"), Qt::FindDirectChildrenOnly))
        return static_cast<Connections *>(known);
    return new Connections(ctx);
}

Connections::Connections(const AppContext &ctx)
    : QObject(ctx.window)
    , m_ctx(ctx)
    , m_auth(std::make_unique<OAuth>(prefs().value(kSignIns).toByteArray()))
    , m_tunnel(new Tunnel(this))
{
    setObjectName(QStringLiteral("wpConnections"));
    m_auth->save = [](const QByteArray &data) { prefs().setValue(kSignIns, data); };
    m_auth->signedIn = [this](const QString &) { emit changed(); };
    connect(m_tunnel, &Tunnel::changed, this, [this]() {
        m_auth->setBase(m_tunnel->url().toLatin1());
        emit changed();
    });
    connect(this, &Connections::changed, this, &Connections::update);
}

Connections::~Connections()
{
    http::closePublic(m_ctx.doc); // It uses our sign-in
}

void Connections::restore()
{
    if (prefs().value(kOn, false).toBool())
        setLocal(true);
    // Only an address that is the same as last time is of use again.
    if (prefs().value(kPublicOn, false).toBool() && !prefs().value(kToken).toString().isEmpty())
        setPublic(true);
}

bool Connections::isLocal() const
{
    return http::status(m_ctx.doc).running;
}

void Connections::setLocal(bool on)
{
    prefs().setValue(kOn, on);
    if (on) {
        http::start(m_ctx, quint16(prefs().value(kPort, http::kDefaultPort).toUInt()),
            prefs().value(kNeedsKey, false).toBool() ? http::Access::Key : http::Access::Open);
        listen(m_ctx, localName());
    } else {
        http::stop(m_ctx.doc);
        stopListening(m_ctx, localName());
    }
    emit changed();
}

void Connections::restartLocal()
{
    if (isLocal())
        setLocal(true);
}

void Connections::setPublic(bool on)
{
    prefs().setValue(kPublicOn, on);
    m_public = on;
    if (on) {
        openDoor();
    } else {
        m_tunnel->stop();
        http::closePublic(m_ctx.doc);
    }
    emit changed();
}

void Connections::openDoor()
{
    const QString token = prefs().value(kToken).toString();
    const auto door = http::openPublic(m_ctx, m_auth.get(), token.isEmpty() ? 0 : kPublicPort);
    if (door.running)
        m_tunnel->start(door.port, prefs().value(kHost).toString(), token);
}

QString Connections::localUrl() const
{
    return http::status(m_ctx.doc).url;
}

QString Connections::publicUrl() const
{
    return m_tunnel->url().isEmpty() ? QString() : m_tunnel->url() + QStringLiteral("/mcp");
}

QString Connections::localConfiguration(bool program) const
{
    QJsonObject config;
    if (program) {
        const auto [command, args] = helper();
        config = { { "mcpServers", QJsonObject { { "widerpro", QJsonObject { { "command", command }, { "args", QJsonArray::fromStringList(args) } } } } } };
    } else {
        config = http::clientConfiguration(m_ctx.doc);
    }
    return QString::fromUtf8(QJsonDocument(config).toJson());
}

void Connections::update()
{
    const bool any = isLocal() || m_public;
    if (!any) {
        delete m_button;
        return;
    }
    if (!m_button) {
        m_button = new kit::IconButton(QStringLiteral("actions/connect"), {}, m_ctx.window);
        m_button->setObjectName(QStringLiteral("mcpIndicator"));
        connect(m_button, &QToolButton::clicked, this, [this]() { showConnections(m_ctx); });
        wp::showIndicator(m_ctx.window, m_button);
    }
    m_button->setToolTip(m_tunnel->state() == Tunnel::State::On
            ? tr("Connected apps can reach WiderPro, also from the internet. Click to change.")
            : tr("Connected apps on this computer can reach WiderPro. Click to change."));
}

// ---- The window ---------------------------------------------------------------------------

namespace {

    QLabel *note(const QString &text, QWidget *parent)
    {
        auto *l = new QLabel(text, parent);
        l->setWordWrap(true);
        l->setProperty("dim", true);
        return l;
    }

    // A value to take along, with a button that copies it.
    struct CopyRow {
        QWidget *row = nullptr;
        QLineEdit *text = nullptr;
        QPushButton *copy = nullptr;
    };
    CopyRow copyRow(QVBoxLayout *to, const QString &name, const QString &button)
    {
        CopyRow r;
        r.row = new QWidget;
        auto *h = new QHBoxLayout(r.row);
        h->setContentsMargins(0, 0, 0, 0);
        r.text = new QLineEdit(r.row);
        r.text->setReadOnly(true);
        r.text->setObjectName(name);
        r.copy = new QPushButton(button, r.row);
        r.copy->setObjectName(name + QStringLiteral("Copy"));
        r.copy->setAutoDefault(false);
        h->addWidget(r.text, 1);
        h->addWidget(r.copy);
        to->addWidget(r.row);
        return r;
    }

    void copies(QPushButton *button, const std::function<QString()> &text)
    {
        QObject::connect(button, &QPushButton::clicked, button, [button, text, was = button->text()]() {
            QApplication::clipboard()->setText(text());
            button->setText(QCoreApplication::translate("wp::agent::Connections", "Copied"));
            QTimer::singleShot(1500, button, [button, was]() { button->setText(was); });
        });
    }

    QVBoxLayout *group(QVBoxLayout *to, const QString &title)
    {
        auto *box = new QWidget;
        box->setProperty("card", true);
        auto *v = new QVBoxLayout(box);
        v->setContentsMargins(kit::px(14), kit::px(10), kit::px(14), kit::px(12));
        v->setSpacing(kit::px(8));
        auto *head = new QLabel(title);
        QFont f = head->font();
        f.setBold(true);
        head->setFont(f);
        v->addWidget(head);
        to->addWidget(box);
        return v;
    }

} // namespace

void showConnections(const AppContext &ctx)
{
    auto *all = Connections::of(ctx);
    if (!all)
        return;
    if (auto *open = ctx.window->findChild<QDialog *>("mcpSettings")) {
        open->raise();
        open->activateWindow();
        return;
    }
    const auto tr = [](const char *text) { return QCoreApplication::translate("wp::agent::Connections", text); };
    auto *dialog = new QDialog(ctx.window);
    dialog->setObjectName("mcpSettings");
    dialog->setProperty("wpPersonOnly", true); // Not for the clients it is about
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(tr("Connected Apps (MCP)"));
    dialog->resize(kit::px(520), kit::px(640));
    auto *outer = new QVBoxLayout(dialog);
    outer->setContentsMargins(0, 0, 0, 0);
    auto *scroll = new QScrollArea(dialog);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    outer->addWidget(scroll);
    auto *body = new QWidget;
    scroll->setWidget(body);
    auto *page = new QVBoxLayout(body);
    page->setSpacing(kit::px(12));

    // On this computer
    auto *v = group(page, tr("On this computer"));
    auto *local = new kit::Toggle(tr("Apps on this computer may use WiderPro"));
    local->setObjectName("mcpLocal");
    v->addWidget(local);
    v->addWidget(note(tr("AI assistants and scripts can then draw, edit, look and save in WiderPro. No key is needed. Web pages cannot use it. "
                         "It stays on until you turn it off."), body));
    const CopyRow address = copyRow(v, "mcpUrl", tr("Copy Address"));
    const CopyRow program = copyRow(v, "mcpProgram", tr("Copy Configuration"));
    program.text->setToolTip(tr("For apps that start a program instead of using an address. It also starts WiderPro when it is not running."));
    auto *state = note({}, body);
    state->setObjectName("mcpStatus");
    v->addWidget(state);

    // From the internet
    v = group(page, tr("From the internet"));
    auto *open = new kit::Toggle(tr("Chat apps on the internet may connect"));
    open->setObjectName("mcpPublic");
    v->addWidget(open);
    v->addWidget(note(tr("For assistants that do not run on this computer. WiderPro gets a secure address through a Cloudflare tunnel. Add it in the chat "
                         "app as a custom connector: it opens a page that asks for the code below. Nobody gets in without it."), body));
    const CopyRow outside = copyRow(v, "mcpPublicUrl", tr("Copy Address"));
    auto *code = new QLabel(body);
    code->setObjectName("mcpCode");
    QFont large = code->font();
    large.setPointSizeF(large.pointSizeF() * 1.9);
    large.setBold(true);
    code->setFont(large);
    code->setTextInteractionFlags(Qt::TextSelectableByMouse);
    code->setAlignment(Qt::AlignCenter);
    v->addWidget(code);
    auto *tunnel = note({}, body);
    tunnel->setObjectName("mcpTunnel");
    v->addWidget(tunnel);
    auto *row = new QHBoxLayout;
    auto *load = new QPushButton(tr("Download the Tunnel Program"), body);
    load->setObjectName("mcpDownload");
    auto *key = new QPushButton(tr("Copy Key for Scripts"), body);
    key->setToolTip(tr("For programs that cannot sign in: send it as \"Authorization: Bearer KEY\". Keep it secret."));
    auto *out = new QPushButton(tr("Sign Everybody Out"), body);
    for (QPushButton *b : { load, key, out }) {
        b->setAutoDefault(false);
        row->addWidget(b);
    }
    row->addStretch();
    v->addLayout(row);
    auto *own = new kit::Section(tr("An address of your own"));
    auto *ownBody = new QWidget;
    auto *ov = new QVBoxLayout(ownBody);
    ov->setContentsMargins(0, 0, 0, 0);
    ov->addWidget(note(tr("The address is another one after each start. With a Cloudflare account it can stay the same: make a tunnel there that leads to "
                          "http://localhost:%1, and enter its name and token.").arg(kPublicPort), body));
    auto *host = new QLineEdit(prefs().value(kHost).toString());
    host->setPlaceholderText(QStringLiteral("widerpro.example.com"));
    auto *token = new QLineEdit(prefs().value(kToken).toString());
    token->setPlaceholderText(tr("Token of the tunnel"));
    token->setEchoMode(QLineEdit::PasswordEchoOnEdit);
    ov->addWidget(host);
    ov->addWidget(token);
    own->setBody(ownBody);
    own->setFolded(prefs().value(kToken).toString().isEmpty());
    v->addWidget(own);
    v->addWidget(ownBody);

    // Files
    v = group(page, tr("Files"));
    auto *files = new kit::Toggle(tr("Apps may save pictures and copies of the project"));
    files->setObjectName("mcpFiles");
    files->setChecked(prefs().value("mcp/files", true).toBool());
    v->addWidget(files);
    auto *anywhere = new kit::Toggle(tr("Apps on this computer may save and open anywhere"));
    anywhere->setObjectName("mcpAnywhere");
    anywhere->setChecked(prefs().value("mcp/anywhere", true).toBool());
    v->addWidget(anywhere);
    const CopyRow folder = copyRow(v, "mcpFolder", tr("Choose..."));
    v->addWidget(note(tr("Pictures and files for apps are in this folder, and they are never replaced or deleted. Apps on this computer may also save a project or a picture at a path they name."), body));

    // More
    auto *more = new kit::Section(tr("More"));
    auto *moreBody = new QWidget;
    auto *mv = new QVBoxLayout(moreBody);
    mv->setContentsMargins(0, 0, 0, 0);
    auto *ask = new kit::Toggle(tr("Ask me before menu commands and settings are used"));
    ask->setObjectName("mcpAsk");
    ask->setChecked(prefs().value("mcp/ask", false).toBool());
    auto *needsKey = new kit::Toggle(tr("Apps on this computer need a key too"));
    needsKey->setObjectName("mcpNeedsKey");
    needsKey->setChecked(prefs().value(kNeedsKey, false).toBool());
    auto *portRow = new QHBoxLayout;
    auto *port = new QSpinBox;
    port->setObjectName("httpPort");
    port->setRange(1024, 65000);
    port->setValue(int(prefs().value(kPort, http::kDefaultPort).toUInt()));
    portRow->addWidget(new QLabel(tr("Port")));
    portRow->addWidget(port);
    portRow->addStretch();
    mv->addWidget(ask);
    mv->addWidget(needsKey);
    mv->addLayout(portRow);
    more->setBody(moreBody);
    more->setFolded(true);
    page->addWidget(more);
    page->addWidget(moreBody);
    page->addStretch();

    const auto refresh = [=]() {
        const auto here = http::status(ctx.doc), there = http::publicStatus(ctx.doc);
        local->setChecked(here.running);
        open->setChecked(all->isPublic());
        for (const CopyRow &r : { address, program })
            r.row->setVisible(here.running);
        address.text->setText(here.url);
        program.text->setText(helper().first.isEmpty() ? tr("The helper program is missing") : helper().first);
        program.copy->setEnabled(!helper().first.isEmpty());
        state->setVisible(here.running);
        state->setText(here.usedFallback ? tr("Port %1 is in use by another program, so the address is another one now.").arg(here.requestedPort)
                : here.clients           ? QCoreApplication::translate("wp::agent::Connections", "%n app(s) connected", nullptr, here.clients)
                                         : tr("Waiting for an app"));
        const auto at = all->tunnel()->state();
        const bool up = all->isPublic() && at == Tunnel::State::On;
        outside.row->setVisible(up);
        outside.text->setText(all->publicUrl());
        code->setVisible(up);
        code->setText(all->signIn()->code());
        load->setVisible(all->isPublic() && at == Tunnel::State::Missing);
        key->setVisible(up);
        out->setVisible(all->isPublic() && !all->signIn()->connected().isEmpty());
        QString text;
        switch (at) {
        case Tunnel::State::Missing:
            text = tr("This needs \"cloudflared\", a free program by Cloudflare (about 60 MB). WiderPro can load it from Cloudflare's own page and checks that it is complete.");
            break;
        case Tunnel::State::Loading:
            text = tr("Loading the tunnel program... %1 %").arg(all->tunnel()->percent());
            break;
        case Tunnel::State::Starting:
            text = tr("Opening the tunnel...");
            break;
        case Tunnel::State::Failed:
            text = all->tunnel()->problem();
            break;
        default:
            if (const QStringList names = all->signIn()->connected(); up && !names.isEmpty())
                text = tr("Signed in: %1").arg(names.join(QStringLiteral(", ")));
            break;
        }
        tunnel->setVisible(all->isPublic() && !text.isEmpty());
        tunnel->setText(text);
        folder.text->setText(filesFolder());
        folder.row->setEnabled(files->isChecked());
    };

    QObject::connect(local, &QCheckBox::clicked, dialog, [=](bool on) { all->setLocal(on); });
    QObject::connect(open, &QCheckBox::clicked, dialog, [=](bool on) { all->setPublic(on); });
    copies(address.copy, [=]() { return http::bearerToken(ctx.doc).isEmpty() ? all->localUrl() : all->localConfiguration(false); });
    copies(program.copy, [=]() { return all->localConfiguration(true); });
    copies(outside.copy, [=]() { return all->publicUrl(); });
    copies(key, []() { return http::publicKey(); });
    QObject::connect(load, &QPushButton::clicked, dialog, [=]() {
        // Goes on by itself once the program is there.
        auto *then = new QObject(all);
        QObject::connect(all->tunnel(), &Tunnel::changed, then, [=]() {
            if (all->tunnel()->state() == Tunnel::State::Loading)
                return;
            then->deleteLater();
            if (all->isPublic() && all->tunnel()->state() == Tunnel::State::Off)
                QTimer::singleShot(0, all, [all]() { all->setPublic(true); });
        });
        all->tunnel()->download();
    });
    QObject::connect(out, &QPushButton::clicked, dialog, [=]() {
        all->signIn()->revokeAll();
        http::renewPublicKey();
        if (all->isPublic())
            all->setPublic(true);
        refresh();
    });
    const auto ownChanged = [=]() {
        if (host->text() == prefs().value(kHost).toString() && token->text() == prefs().value(kToken).toString())
            return;
        prefs().setValue(kHost, host->text().trimmed());
        prefs().setValue(kToken, token->text().trimmed());
        if (all->isPublic())
            all->setPublic(true);
    };
    QObject::connect(host, &QLineEdit::editingFinished, dialog, ownChanged);
    QObject::connect(token, &QLineEdit::editingFinished, dialog, ownChanged);
    QObject::connect(files, &QCheckBox::toggled, dialog, [=](bool on) {
        prefs().setValue("mcp/files", on);
        refresh();
    });
    QObject::connect(anywhere, &QCheckBox::toggled, dialog, [](bool on) { prefs().setValue("mcp/anywhere", on); });
    QObject::connect(folder.copy, &QPushButton::clicked, dialog, [=]() {
        const QString path = QFileDialog::getExistingDirectory(dialog, tr("Folder for Connected Apps"), filesFolder());
        if (!path.isEmpty())
            setFilesFolder(path);
        refresh();
    });
    QObject::connect(ask, &QCheckBox::toggled, dialog, [](bool on) { prefs().setValue("mcp/ask", on); });
    QObject::connect(needsKey, &QCheckBox::toggled, dialog, [=](bool on) {
        prefs().setValue(kNeedsKey, on);
        all->restartLocal();
    });
    QObject::connect(port, &QSpinBox::editingFinished, dialog, [=]() {
        if (port->value() == int(prefs().value(kPort, http::kDefaultPort).toUInt()))
            return;
        prefs().setValue(kPort, port->value());
        all->restartLocal();
    });
    QObject::connect(all, &Connections::changed, dialog, refresh);
    auto *timer = new QTimer(dialog); // Clients come and go, and codes are used up
    QObject::connect(timer, &QTimer::timeout, dialog, refresh);
    timer->start(500);
    refresh();
    dialog->show();
}

WP_REGISTER_COMMAND({ "window.mcp", QT_TRANSLATE_NOOP("wp::Commands", "Connected Apps (MCP)..."), "Window", 850, {},
    showConnections })

} // namespace wp::agent
