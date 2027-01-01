#include "agent/HttpServer.h"

#include "app/Preferences.h"
#include "app/StatusTask.h"

#include "agent/Mcp.h"
#include "core/Document.h"

#include <QCryptographicHash>
#include <QHash>
#include <QHostAddress>
#include <QJsonDocument>
#include <QMainWindow>
#include <QNetworkProxy>
#include <QPointer>
#include <QPushButton>
#include <QStatusBar>
#include <QRandomGenerator>
#include <QSet>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>

#include <array>
#include <memory>

namespace wp::agent::http {
namespace {

    constexpr int headerLimit = 16 * 1024;
    constexpr int bodyLimit = 512 * 1024;
    constexpr int connectionLimit = 16;
    constexpr int headerTimeout = 2000; // ms, until the request has shown the token
    constexpr int bodyTimeout = 15000;
    constexpr auto version = "2025-11-25";

    QByteArray randomId()
    {
        std::array<quint32, 8> words;
        QRandomGenerator::system()->generate(words.begin(), words.end());
        return QByteArray(reinterpret_cast<const char *>(words.data()), sizeof(words))
            .toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals);
    }

    struct Request {
        QByteArray method;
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
        if (first[1] != "/mcp")
            r.method.clear();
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
        return !r.headers.contains("transfer-encoding") && !r.headers.contains("content-encoding");
    }

    void reply(
        QTcpSocket *socket, QByteArray status, QByteArray body = { }, QByteArray session = { })
    {
        QByteArray headers
            = "HTTP/1.1 " + status + "\r\nConnection: close\r\nCache-Control: no-store\r\n";
        if (status.startsWith("401"))
            headers += "WWW-Authenticate: Bearer\r\n";
        if (status.startsWith("503"))
            headers += "Retry-After: 1\r\n";
        if (status.startsWith("405"))
            headers += "Allow: POST, DELETE\r\n";
        if (!session.isEmpty())
            headers += "Mcp-Session-Id: " + session + "\r\n";
        if (!body.isEmpty())
            headers += "Content-Type: application/json\r\n";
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
        explicit Server(AppContext ctx)
            : QTcpServer(ctx.doc)
            , context(ctx)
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
            if (!listen(QHostAddress::LocalHost, preferred)
                && (!preferred || !listen(QHostAddress::LocalHost, 0))) {
                info.error = errorString();
                return info;
            }
            // The user may want to keep the key, so that a client need not be set
            // up again after each start.
            auto *prefs = Preferences::instance();
            const bool keep = prefs->value("mcp/keepKey", false).toBool();
            token = keep ? prefs->value("mcp/key").toByteArray() : QByteArray();
            if (token.size() < 32)
                token = randomId();
            prefs->setValue("mcp/key", keep ? QVariant(token) : QVariant());
            authHash = QCryptographicHash::hash(token, QCryptographicHash::Sha256);
            authority = "127.0.0.1:" + QByteArray::number(serverPort());
            info.port = serverPort();
            info.usedFallback = preferred && preferred != info.port;
            info.url = QString::fromLatin1("http://" + authority + "/mcp");
            info.running = true;
            current = info;
            if (context.window) {
                indicator = new QPushButton(QObject::tr("MCP HTTP %1 · Stop").arg(info.port),
                    context.window);
                indicator->setObjectName("httpStop");
                wp::showIndicator(context.window, indicator);
                connect(indicator, &QPushButton::clicked, this, &Server::shutdown);
            }
            return info;
        }

        void shutdown()
        {
            if (!current.running)
                return;
            current = { };
            if (indicator) {
                indicator->hide();
                indicator->deleteLater();
            }
            close();
            token.clear();
            authHash.clear();
            clients.clear();
            const auto pending = sockets;
            for (auto *socket : pending)
                socket->abort();
            deleteLater();
        }

        Status current;
        QByteArray token;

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
            if (h.value("host") != authority
                || (h.contains("origin") && h.value("origin") != "http://" + authority))
                return "403 Forbidden";
            auto auth = h.value("authorization");
            if (auth.size() != 7 + token.size() || auth.left(7).toLower() != "bearer "
                || QCryptographicHash::hash(auth.mid(7), QCryptographicHash::Sha256) != authHash)
                return "401 Unauthorized";
            if (r.method.isEmpty())
                return "404 Not Found";
            if (r.method != "POST" && r.method != "DELETE")
                return "405 Method Not Allowed";
            if (h.contains("mcp-protocol-version") && h.value("mcp-protocol-version") != version)
                return "400 Bad Request";
            if (h.contains("expect"))
                return "417 Expectation Failed";
            const auto length = h.value("content-length");
            if (length.isEmpty() && (r.method == "POST" || h.contains("content-length")))
                return "411 Length Required";
            r.length = 0;
            for (char ch : length) {
                if (ch < '0' || ch > '9')
                    return "400 Bad Request";
                r.length = r.length * 10 + ch - '0';
                if (r.length > bodyLimit)
                    return "413 Content Too Large";
            }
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
                if (!error.isEmpty())
                    return reply(socket, error);
                authorized.insert(socket);
                deadline->start(bodyTimeout);
            }
            if (socket->bytesAvailable() < r.length)
                return;
            if (socket->bytesAvailable() > r.length)
                return reply(socket, "400 Bad Request");
            // A native tool can open a nested event loop. Do not admit a second
            // operation on this document while the first one is still executing.
            if (busy)
                return reply(socket, "503 Service Unavailable");
            deadline->stop();
            const auto payload = socket->read(r.length);
            const auto message = QJsonDocument::fromJson(payload).object();
            const auto id = r.headers.value("mcp-session-id");
            if (r.method == "DELETE") {
                if (id.isEmpty())
                    return reply(socket, "400 Bad Request");
                return reply(socket, clients.remove(id) ? "204 No Content" : "404 Not Found");
            }
            if (message.value("jsonrpc") != "2.0" || message.value("method").toString().isEmpty())
                return reply(socket, "400 Bad Request");
            const bool init = message.value("method") == "initialize";
            if (init
                && (!id.isEmpty()
                    || (!message.value("id").isString() && !message.value("id").isDouble())))
                return reply(socket, "400 Bad Request");
            if (!init && id.isEmpty())
                return reply(socket, "400 Bad Request");
            // Authenticated sessions stay valid until DELETE or listener shutdown.
            // Keep the session alive if a tool enters a nested event loop.
            auto client = init ? std::make_shared<McpSession>(context) : clients.value(id);
            if (!client)
                return reply(socket, "404 Not Found");
            QPointer<Server> alive(this);
            QPointer<QTcpSocket> peer(socket);
            busy = true;
            // The answer may come later. `client` is held until then, so that a
            // DELETE cannot take the session away in the middle of its work.
            client->receive(payload, [this, alive, peer, init, client](QByteArray body) {
                if (!alive)
                    return;
                busy = false;
                if (!current.running || !peer || peer->state() != QAbstractSocket::ConnectedState)
                    return;
                QByteArray newId;
                if (init) {
                    newId = randomId();
                    clients.insert(newId, client);
                }
                if (body.isEmpty())
                    return reply(peer, "202 Accepted");
                if (body.endsWith('\n'))
                    body.chop(1);
                reply(peer, "200 OK", body, newId);
            });
        }

        AppContext context;
        QPointer<QPushButton> indicator;
        QByteArray authHash, authority;
        QList<QTcpSocket *> sockets; // Oldest first
        QSet<QTcpSocket *> authorized;
        QHash<QByteArray, std::shared_ptr<McpSession>> clients;
        bool busy = false;
    };

    Server *active(Document *doc)
    {
        if (doc)
            for (auto *child : doc->children())
                if (auto *server = dynamic_cast<Server *>(child); server && server->current.running)
                    return server;
        return nullptr;
    }
} // namespace

Status start(const AppContext &ctx, quint16 preferredPort)
{
    if (!ctx.doc) {
        Status result;
        result.error = QObject::tr("An open document is required.");
        return result;
    }
    stop(ctx.doc);
    auto *server = new Server(ctx);
    auto info = server->open(preferredPort);
    if (!info.running)
        delete server;
    return info;
}

void stop(Document *doc)
{
    if (auto *server = active(doc))
        server->shutdown();
}

Status status(Document *doc)
{
    if (auto *server = active(doc))
        return server->current;
    return { };
}

QString bearerToken(Document *doc)
{
    if (auto *server = active(doc))
        return QString::fromLatin1(server->token);
    return { };
}

QJsonObject clientConfiguration(Document *doc)
{
    auto info = status(doc);
    if (!info.running)
        return { };
    QJsonObject headers { { "Authorization", "Bearer " + bearerToken(doc) } };
    QJsonObject config { { "type", "http" }, { "url", info.url }, { "headers", headers } };
    return { { "mcpServers", QJsonObject { { "widerpro", config } } } };
}
} // namespace wp::agent::http
