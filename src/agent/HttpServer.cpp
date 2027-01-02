#include "agent/HttpServer.h"

#include "app/Preferences.h"

#include "agent/Mcp.h"
#include "agent/OAuth.h"
#include "core/Document.h"

#include <QCryptographicHash>
#include <QHash>
#include <QHostAddress>
#include <QJsonDocument>
#include <QMainWindow>
#include <QNetworkProxy>
#include <QPointer>
#include <QSet>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>

#include <functional>
#include <memory>

namespace wp::agent::http {
namespace {

    constexpr int headerLimit = 16 * 1024;
    constexpr int bodyLimit = 4 * 1024 * 1024;
    constexpr int connectionLimit = 16;
    constexpr int headerTimeout = 2000; // ms, until the request has shown the token
    constexpr int bodyTimeout = 15000;
    constexpr int waitingLimit = 32;
    constexpr int sessionLimit = 64;

    struct Request {
        QByteArray method, path, query;
        bool chunked = false;
        QHash<QByteArray, QByteArray> headers;
        int length = -1;
    };

    // One request per socket. Never interpret trailing bytes as another request.
    bool parseHeaders(QByteArray raw, Request &r)
    {
        if (raw.contains('\0'))
            return false;
        auto lines = raw.split('\n');
        for (int i = 0; i < lines.size(); ++i) {
            auto &line = lines[i];
            if (i + 1 < lines.size()) {
                if (!line.endsWith('\r'))
                    return false;
                line.chop(1);
            }
            for (unsigned char ch : line)
                if (ch < 32 || ch == 127)
                    return false;
        }
        const auto first = lines.takeFirst().split(' ');
        if (first.size() != 3 || first[2] != "HTTP/1.1" || first[0].isEmpty())
            return false;
        r.method = first[0];
        const auto mark = first[1].indexOf('?');
        r.path = mark < 0 ? first[1] : first[1].left(mark);
        r.query = mark < 0 ? QByteArray() : first[1].mid(mark + 1);
        for (const auto &line : lines) {
            const auto colon = line.indexOf(':');
            if (colon <= 0)
                return false;
            auto name = line.left(colon).toLower();
            for (char ch : name)
                if (!(ch >= 'a' && ch <= 'z') && !(ch >= '0' && ch <= '9') && ch != '-'
                    && ch != '_')
                    return false;
            if (r.headers.contains(name))
                return false;
            r.headers.insert(name, line.mid(colon + 1).trimmed());
        }
        // A tunnel may pass a body on in pieces; one of both, never both.
        r.chunked = r.headers.value("transfer-encoding").toLower() == "chunked";
        return (!r.headers.contains("transfer-encoding") || (r.chunked && !r.headers.contains("content-length")))
            && !r.headers.contains("content-encoding");
    }

    // The body out of its pieces. 0: more has to come, -1: broken or too long,
    // otherwise how many bytes it took.
    qsizetype joinPieces(const QByteArray &raw, QByteArray *out)
    {
        qsizetype at = 0;
        for (;;) {
            const auto end = raw.indexOf("\r\n", at);
            if (end < 0)
                return raw.size() - at > 64 ? -1 : 0;
            bool ok = false;
            const int size = raw.mid(at, end - at).split(';').first().trimmed().toInt(&ok, 16);
            if (!ok || size < 0 || out->size() + size > bodyLimit)
                return -1;
            at = end + 2;
            if (raw.size() < at + size + 2)
                return 0;
            if (raw.mid(at + size, 2) != "\r\n")
                return -1;
            out->append(raw.mid(at, size));
            at += size + 2;
            if (!size)
                return at;
        }
    }

    void reply(
        QTcpSocket *socket, QByteArray status, QByteArray body = { }, QByteArray session = { },
        const QList<std::pair<QByteArray, QByteArray>> &more = { }, const QByteArray &type = "application/json")
    {
        QByteArray headers
            = "HTTP/1.1 " + status + "\r\nConnection: close\r\nCache-Control: no-store\r\n";
        if (status.startsWith("401") && more.isEmpty())
            headers += "WWW-Authenticate: Bearer\r\n";
        for (const auto &[name, value] : more)
            headers += name + ": " + value + "\r\n";
        headers += "X-Content-Type-Options: nosniff\r\n";
        if (status.startsWith("503"))
            headers += "Retry-After: 1\r\n";
        if (status.startsWith("405"))
            headers += "Allow: POST, DELETE\r\n";
        if (!session.isEmpty())
            headers += "Mcp-Session-Id: " + session + "\r\n";
        if (!body.isEmpty())
            headers += "Content-Type: " + type + "\r\n";
        if (!status.startsWith("204"))
            headers += "Content-Length: " + QByteArray::number(body.size()) + "\r\n";
        headers += "\r\n";
        socket->write(headers);
        if (!body.isEmpty())
            socket->write(body);
        QTimer::singleShot(30000, socket, &QTcpSocket::abort);
        socket->disconnectFromHost();
    }

    class Server final : public QTcpServer {
    public:
        Server(AppContext ctx, Access mode, OAuth *signIn = nullptr)
            : QTcpServer(ctx.doc)
            , access(mode)
            , context(ctx)
            , auth(signIn)
        {
            setProxy(QNetworkProxy::NoProxy);
            if (ctx.window)
                connect(ctx.window, &QObject::destroyed, this, &Server::shutdown);
            connect(this, &QTcpServer::newConnection, this, &Server::acceptSockets);
        }

        Status open(quint16 preferred)
        {
            Status info;
            info.requestedPort = preferred;
            bool listening = listen(QHostAddress::LocalHost, preferred);
            // Stay near the usual port, so that it is found again.
            for (int i = 1; !listening && preferred && preferred < 65000 && i < 8; ++i)
                listening = listen(QHostAddress::LocalHost, quint16(preferred + i));
            if (!listening && (!preferred || !listen(QHostAddress::LocalHost, 0))) {
                info.error = errorString();
                return info;
            }
            auto *prefs = Preferences::instance();
            if (access == Access::Key) {
                token = prefs->value("mcp/key").toByteArray();
                if (token.size() < 32)
                    token = randomSecret();
                prefs->setValue("mcp/key", token);
            } else if (access == Access::Public) {
                token = publicKey().toLatin1();
            }
            authHash = QCryptographicHash::hash(token, QCryptographicHash::Sha256);
            authority = "127.0.0.1:" + QByteArray::number(serverPort());
            info.port = serverPort();
            info.usedFallback = preferred && preferred != info.port;
            info.url = QString::fromLatin1("http://" + authority + "/mcp");
            info.running = true;
            current = info;
            return info;
        }

        void shutdown()
        {
            if (!current.running)
                return;
            current = { };
            close();
            token.clear();
            authHash.clear();
            clients.clear();
            waiting.clear();
            const auto pending = sockets;
            for (auto *socket : pending)
                socket->abort();
            deleteLater();
        }

        void renewToken(const QByteArray &fresh)
        {
            token = fresh;
            authHash = QCryptographicHash::hash(token, QCryptographicHash::Sha256);
        }
        int sessions() const { return int(clients.size()); }

        Status current;
        QByteArray token;
        const Access access;

    private:
        void acceptSockets()
        {
            while (hasPendingConnections()) {
                auto *socket = nextPendingConnection();
                if (!current.running
                    || socket->peerAddress() != QHostAddress(QHostAddress::LocalHost)
                    || (sockets.size() >= connectionLimit && !evictStranger())) {
                    socket->abort();
                    socket->deleteLater();
                    continue;
                }
                sockets.append(socket);
                socket->setReadBufferSize(headerLimit + bodyLimit + 1);
                connect(socket, &QTcpSocket::disconnected, this, [this, socket] {
                    sockets.removeOne(socket);
                    authorized.remove(socket);
                    socket->deleteLater();
                });
                // A complete tool call may take longer than the input timeout.
                // Do not drop its reply after the edit has already committed.
                auto *deadline = new QTimer(socket);
                deadline->setSingleShot(true);
                connect(deadline, &QTimer::timeout, socket, &QTcpSocket::abort);
                deadline->start(headerTimeout);
                auto request = std::make_shared<Request>();
                auto read = [this, socket, request, deadline] {
                    if (current.running && socket->state() == QAbstractSocket::ConnectedState)
                        receive(socket, *request, deadline);
                };
                connect(socket, &QTcpSocket::readyRead, this, read);
                // Queue any bytes that arrived before readyRead was connected.
                if (socket->bytesAvailable())
                    QTimer::singleShot(0, socket, read);
            }
        }

        // Without the token a connection must not keep the real client out.
        bool evictStranger()
        {
            for (int i = 0; i < sockets.size(); ++i) {
                auto *socket = sockets.at(i);
                if (authorized.contains(socket))
                    continue;
                sockets.removeAt(i);
                socket->abort();
                socket->deleteLater();
                return true;
            }
            return false;
        }

        QByteArray validate(Request &r)
        {
            const auto &h = r.headers;
            const QByteArray host = h.value("host").toLower(), port = ":" + QByteArray::number(current.port);
            if (access == Access::Public) {
                // Only under its own address, and from its own pages.
                const QByteArray own = auth->base();
                if (own.isEmpty() || "https://" + host != own)
                    return "403 Forbidden";
                if (r.chunked)
                    r.length = 0; // See receive
                if (OAuth::handles(r.path)) {
                    if (h.contains("origin") && h.value("origin") != own && r.path == "/authorize")
                        return "403 Forbidden";
                    return length(r, false);
                }
            } else {
                // Web pages must not reach it: their browser names their origin,
                // and a name that was pointed here is not ours.
                if (host != authority && host != "localhost" + port)
                    return "403 Forbidden";
                if (h.contains("origin") && h.value("origin") != "http://" + host)
                    return "403 Forbidden";
                if (r.chunked)
                    return "400 Bad Request";
            }
            if (access != Access::Open) {
                const auto given = h.value("authorization");
                const bool bearer = given.left(7).toLower() == "bearer ";
                const QByteArray key = given.mid(7);
                if (!bearer
                    || (QCryptographicHash::hash(key, QCryptographicHash::Sha256) != authHash
                        && (!auth || auth->client(key).isEmpty())))
                    return "401 Unauthorized";
            }
            if (r.path != "/mcp" || !r.query.isEmpty())
                return "404 Not Found";
            if (r.method != "POST" && r.method != "DELETE")
                return "405 Method Not Allowed";
            if (h.contains("mcp-protocol-version") && !protocolVersions().contains(h.value("mcp-protocol-version")))
                return "400 Bad Request";
            return length(r, true);
        }

        QByteArray length(Request &r, bool mcp)
        {
            const auto &h = r.headers;
            if (h.contains("expect"))
                return "417 Expectation Failed";
            const auto length = h.value("content-length");
            if (length.isEmpty() && !r.chunked && (r.method == "POST" || h.contains("content-length")))
                return "411 Length Required";
            r.length = 0;
            for (char ch : length) {
                if (ch < '0' || ch > '9')
                    return "400 Bad Request";
                r.length = r.length * 10 + ch - '0';
                if (r.length > bodyLimit)
                    return "413 Content Too Large";
            }
            if (!mcp)
                return { };
            if (r.method == "DELETE")
                return r.length ? QByteArray("400 Bad Request") : QByteArray();
            if (h.value("content-type").split(';').first().trimmed().toLower()
                != "application/json")
                return "415 Unsupported Media Type";
            if (h.contains("accept")) {
                bool json = false;
                for (const auto &item : h.value("accept").toLower().split(',')) {
                    const auto type = item.split(';').first().trimmed();
                    json |= type == "application/json" || type == "*/*" || type == "application/*";
                }
                if (!json)
                    return "406 Not Acceptable";
            }
            return { };
        }

        void receive(QTcpSocket *socket, Request &r, QTimer *deadline)
        {
            if (r.length < 0) {
                auto raw = socket->peek(headerLimit);
                const int end = int(raw.indexOf("\r\n\r\n"));
                if (end < 0) {
                    if (raw.size() >= headerLimit)
                        reply(socket, "431 Request Header Fields Too Large");
                    return;
                }
                socket->read(end + 4);
                if (!parseHeaders(raw.left(end), r))
                    return reply(socket, "400 Bad Request");
                auto error = validate(r);
                if (error.startsWith("401") && auth)
                    return reply(socket, error, { }, { }, { { "WWW-Authenticate", auth->challenge() } });
                if (!error.isEmpty())
                    return reply(socket, error);
                authorized.insert(socket);
                deadline->start(bodyTimeout);
            }
            QByteArray payload;
            if (r.chunked) {
                const auto took = joinPieces(socket->peek(headerLimit + bodyLimit), &payload);
                if (!took)
                    return;
                if (took < 0 || took != socket->bytesAvailable())
                    return reply(socket, "400 Bad Request");
                socket->read(took);
            } else {
                if (socket->bytesAvailable() < r.length)
                    return;
                if (socket->bytesAvailable() > r.length)
                    return reply(socket, "400 Bad Request");
                payload = socket->read(r.length);
            }
            deadline->stop();
            if (auth && OAuth::handles(r.path)) {
                const auto out = auth->handle({ r.method, r.path, r.query, r.headers.value("content-type"), payload });
                return reply(socket, out.status, out.body, { }, out.headers, out.type);
            }
            serve(socket, r, payload);
        }

        void serve(QTcpSocket *socket, const Request &r, const QByteArray &payload)
        {
            // One after the other: a tool can open a nested event loop, and
            // the document takes one operation at a time. Clients that send
            // several at once do not have to know about that.
            if (busy) {
                if (waiting.size() >= waitingLimit)
                    return reply(socket, "503 Service Unavailable");
                waiting.append([this, peer = QPointer<QTcpSocket>(socket), r, payload]() {
                    if (peer && peer->state() == QAbstractSocket::ConnectedState)
                        serve(peer, r, payload);
                    else
                        next();
                });
                return;
            }
            const auto message = QJsonDocument::fromJson(payload).object();
            const auto id = r.headers.value("mcp-session-id");
            const auto refuse = [&](const char *status) {
                reply(socket, status);
                next();
            };
            if (r.method == "DELETE")
                return refuse(id.isEmpty() ? "400 Bad Request" : clients.remove(id) ? "204 No Content" : "404 Not Found");
            if (message.value("jsonrpc") != "2.0" || message.value("method").toString().isEmpty())
                return refuse("400 Bad Request");
            const bool init = message.value("method") == "initialize";
            if (init && (!id.isEmpty() || (!message.value("id").isString() && !message.value("id").isDouble())))
                return refuse("400 Bad Request");
            if (!init && id.isEmpty())
                return refuse("400 Bad Request");
            // Sessions stay valid until DELETE or the end of the server. Keep
            // this one alive if a tool enters a nested event loop.
            const auto known = clients.find(id);
            auto client = init ? std::make_shared<McpSession>(context) : known == clients.end() ? nullptr : known->session;
            if (client && init)
                client->setRemote(access == Access::Public);
            if (!client)
                return refuse("404 Not Found");
            if (!init)
                known->used = ++clock;
            QPointer<Server> alive(this);
            QPointer<QTcpSocket> peer(socket);
            busy = true;
            // The answer may come later. `client` is held until then, so that a
            // DELETE cannot take the session away in the middle of its work.
            client->receive(payload, [this, alive, peer, init, client](QByteArray body) {
                if (!alive)
                    return;
                busy = false;
                next();
                if (!current.running || !peer || peer->state() != QAbstractSocket::ConnectedState)
                    return;
                QByteArray newId;
                if (init) {
                    newId = randomSecret();
                    // Clients that come back without a goodbye must not add up.
                    while (clients.size() >= sessionLimit) {
                        auto oldest = clients.begin();
                        for (auto it = clients.begin(); it != clients.end(); ++it)
                            if (it->used < oldest->used)
                                oldest = it;
                        clients.erase(oldest);
                    }
                    clients.insert(newId, { client, ++clock });
                }
                if (body.isEmpty())
                    return reply(peer, "202 Accepted");
                if (body.endsWith('\n'))
                    body.chop(1);
                reply(peer, "200 OK", body, newId);
            });
        }

        void next()
        {
            if (!waiting.isEmpty())
                QTimer::singleShot(0, this, [this] {
                    if (!busy && !waiting.isEmpty())
                        waiting.takeFirst()();
                });
        }

        struct Client {
            std::shared_ptr<McpSession> session;
            quint64 used = 0;
        };
        AppContext context;
        OAuth *auth = nullptr; // Public only
        QByteArray authHash, authority;
        quint64 clock = 0;
        QList<std::function<void()>> waiting;
        QList<QTcpSocket *> sockets; // Oldest first
        QSet<QTcpSocket *> authorized;
        QHash<QByteArray, Client> clients;
        bool busy = false;
    };

    Server *active(Document *doc, bool open = false)
    {
        if (doc)
            for (auto *child : doc->children())
                if (auto *server = dynamic_cast<Server *>(child);
                    server && server->current.running && (server->access == Access::Public) == open)
                    return server;
        return nullptr;
    }

    Status about(Server *server)
    {
        if (!server)
            return { };
        Status s = server->current;
        s.clients = server->sessions();
        return s;
    }

    Status launch(const AppContext &ctx, quint16 port, Access access, OAuth *auth)
    {
        if (!ctx.doc) {
            Status result;
            result.error = QObject::tr("An open document is required.");
            return result;
        }
        if (auto *old = active(ctx.doc, access == Access::Public))
            old->shutdown();
        auto *server = new Server(ctx, access, auth);
        const auto info = server->open(port);
        if (!info.running)
            delete server;
        return info;
    }

    constexpr auto kPublicKey = "mcp/publicKey";
} // namespace

Status start(const AppContext &ctx, quint16 preferredPort, Access access)
{
    return launch(ctx, preferredPort, access == Access::Public ? Access::Key : access, nullptr);
}

void stop(Document *doc)
{
    if (auto *server = active(doc))
        server->shutdown();
}

Status status(Document *doc)
{
    return about(active(doc));
}

Status openPublic(const AppContext &ctx, OAuth *auth, quint16 preferredPort)
{
    return launch(ctx, preferredPort, Access::Public, auth);
}

void closePublic(Document *doc)
{
    if (auto *server = active(doc, true))
        server->shutdown();
}

Status publicStatus(Document *doc)
{
    return about(active(doc, true));
}

QString publicKey()
{
    auto *prefs = Preferences::instance();
    QByteArray key = prefs->value(kPublicKey).toByteArray();
    if (key.size() < 32) {
        key = randomSecret();
        prefs->setValue(kPublicKey, key);
    }
    return QString::fromLatin1(key);
}

void renewPublicKey()
{
    Preferences::instance()->setValue(kPublicKey, randomSecret());
}

QString bearerToken(Document *doc)
{
    if (auto *server = active(doc))
        return QString::fromLatin1(server->token);
    return { };
}

QJsonObject clientConfiguration(Document *doc)
{
    const auto info = status(doc);
    if (!info.running)
        return { };
    QJsonObject config { { "type", "http" }, { "url", info.url } };
    if (const QString key = bearerToken(doc); !key.isEmpty())
        config["headers"] = QJsonObject { { "Authorization", "Bearer " + key } };
    return { { "mcpServers", QJsonObject { { "widerpro", config } } } };
}
} // namespace wp::agent::http
