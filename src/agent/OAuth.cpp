#include "agent/OAuth.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRandomGenerator>
#include <QTimeZone>
#include <QUrl>
#include <QUrlQuery>

#include <array>

namespace wp::agent {

namespace {

    constexpr int kMostClients = 40;
    constexpr int kMostWrong = 5;
    constexpr qint64 kCodeSeconds = 120, kAccessSeconds = 12 * 3600, kRefreshSeconds = 60 * 24 * 3600;

    QString tr(const char *text) { return QCoreApplication::translate("wp::agent::OAuth", text); }

    QByteArray hashed(const QByteArray &secret)
    {
        return QCryptographicHash::hash(secret, QCryptographicHash::Sha256).toHex();
    }

    // Names and values of a form or a query; a name that comes twice is refused.
    bool readForm(const QByteArray &text, QHash<QString, QString> *out)
    {
        // A plus stands for a space here, which QUrlQuery leaves alone.
        const QUrlQuery q(QString::fromLatin1(QByteArray(text).replace('+', "%20")));
        for (const auto &[key, value] : q.queryItems(QUrl::FullyDecoded)) {
            if (out->contains(key))
                return false;
            out->insert(key, value);
        }
        return true;
    }

    // Where the browser may be sent: secure addresses, or a program on the
    // person's own computer.
    bool goodRedirect(const QString &text)
    {
        const QUrl url(text, QUrl::StrictMode);
        if (!url.isValid() || url.host().isEmpty() || url.hasFragment() || !url.userInfo().isEmpty() || text.size() > 2000)
            return false;
        for (const QChar c : text)
            if (c.unicode() < 33 || c.unicode() > 126)
                return false;
        const bool own = url.host() == QLatin1String("localhost") || url.host() == QLatin1String("127.0.0.1")
            || url.host() == QLatin1String("::1");
        return url.scheme() == QLatin1String("https") || (own && url.scheme() == QLatin1String("http"));
    }

    QByteArray withQuery(const QString &redirect, const QList<std::pair<QString, QString>> &items)
    {
        QUrl url(redirect);
        QUrlQuery q(url);
        for (const auto &[key, value] : items)
            q.addQueryItem(key, QString::fromLatin1(QUrl::toPercentEncoding(value)));
        url.setQuery(q);
        return url.toEncoded();
    }

} // namespace

QByteArray randomSecret()
{
    std::array<quint32, 8> words;
    QRandomGenerator::system()->generate(words.begin(), words.end());
    return QByteArray(reinterpret_cast<const char *>(words.data()), sizeof(words))
        .toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals);
}

OAuth::OAuth(QByteArray saved)
{
    renewCode();
    const QJsonObject o = QJsonDocument::fromJson(saved).object();
    const QJsonObject clients = o.value("clients").toObject();
    for (auto it = clients.begin(); it != clients.end(); ++it) {
        Client c;
        c.name = it->toObject().value("name").toString();
        for (const auto &r : it->toObject().value("redirects").toArray())
            if (goodRedirect(r.toString()))
                c.redirects << r.toString();
        m_clients.insert(it.key(), c);
    }
    const QJsonObject refresh = o.value("refresh").toObject();
    for (auto it = refresh.begin(); it != refresh.end(); ++it) {
        Grant g;
        g.client = it->toObject().value("client").toString();
        g.until = QDateTime::fromSecsSinceEpoch(it->toObject().value("until").toInteger(), QTimeZone::UTC);
        if (m_clients.contains(g.client))
            m_refresh.insert(it.key().toLatin1(), g);
    }
}

void OAuth::store() const
{
    if (!save)
        return;
    QJsonObject clients, refresh;
    for (auto it = m_clients.cbegin(); it != m_clients.cend(); ++it)
        clients.insert(it.key(), QJsonObject { { "name", it->name }, { "redirects", QJsonArray::fromStringList(it->redirects) } });
    for (auto it = m_refresh.cbegin(); it != m_refresh.cend(); ++it)
        refresh.insert(QString::fromLatin1(it.key()),
            QJsonObject { { "client", it->client }, { "until", it->until.toSecsSinceEpoch() } });
    save(QJsonDocument(QJsonObject { { "clients", clients }, { "refresh", refresh } }).toJson(QJsonDocument::Compact));
}

void OAuth::tidy()
{
    const QDateTime t = now();
    m_codes.removeIf([&t](auto it) { return it->until < t; });
    m_refresh.removeIf([&t](auto it) { return it->until < t; });
    m_access.removeIf([&t](auto it) { return it->until < t; });
}

void OAuth::renewCode()
{
    const quint32 n = QRandomGenerator::system()->bounded(1000000u);
    const QString digits = QStringLiteral("%1").arg(n, 6, 10, QLatin1Char('0'));
    m_code = digits.left(3) + QLatin1Char(' ') + digits.mid(3);
    m_wrong = 0;
}

QStringList OAuth::connected() const
{
    QStringList out;
    for (const Grant &g : m_refresh)
        if (const QString name = m_clients.value(g.client).name; !out.contains(name))
            out << name;
    out.sort();
    return out;
}

void OAuth::revokeAll()
{
    m_clients.clear();
    m_codes.clear();
    m_refresh.clear();
    m_access.clear();
    renewCode();
    store();
}

QString OAuth::client(const QByteArray &token) const
{
    // Looked up by its hash, so that the time taken tells nothing about it.
    const auto it = m_access.constFind(hashed(token));
    return it == m_access.cend() || it->until < now() ? QString() : m_clients.value(it->client).name;
}

QByteArray OAuth::challenge() const
{
    return "Bearer resource_metadata=\"" + m_base + "/.well-known/oauth-protected-resource/mcp\"";
}

// ---- Answers ---------------------------------------------------------------------

OAuth::Response OAuth::json(const QByteArray &status, const QJsonObject &body) const
{
    return { status, "application/json", QJsonDocument(body).toJson(QJsonDocument::Compact), {} };
}

OAuth::Response OAuth::problem(const char *error, const QString &text, const QByteArray &status) const
{
    return json(status, { { "error", QLatin1String(error) }, { "error_description", text } });
}

bool OAuth::handles(const QByteArray &path)
{
    return path.startsWith("/.well-known/oauth-") || path == "/.well-known/openid-configuration"
        || path == "/register" || path == "/authorize" || path == "/token";
}

OAuth::Response OAuth::handle(const Request &r)
{
    tidy();
    const auto only = [&r](const char *method) { return r.method == method; };
    const Response wrongMethod { "405 Method Not Allowed", {}, {}, {} };
    if (r.path.startsWith("/.well-known/"))
        return only("GET") ? metadata(r.path) : wrongMethod;
    if (r.path == "/register")
        return only("POST") ? registerClient(r.body) : wrongMethod;
    if (r.path == "/authorize")
        return only("GET") || only("POST") ? authorize(r) : wrongMethod;
    if (r.path == "/token")
        return only("POST") ? token(r.body) : wrongMethod;
    return { "404 Not Found", {}, {}, {} };
}

OAuth::Response OAuth::metadata(const QByteArray &path) const
{
    const QString base = QString::fromLatin1(m_base);
    if (path == "/.well-known/oauth-protected-resource" || path == "/.well-known/oauth-protected-resource/mcp")
        return json("200 OK",
            { { "resource", base + "/mcp" }, { "authorization_servers", QJsonArray { base } },
                { "bearer_methods_supported", QJsonArray { "header" } }, { "resource_name", "WiderPro" } });
    if (path == "/.well-known/oauth-authorization-server" || path == "/.well-known/oauth-authorization-server/mcp"
        || path == "/.well-known/openid-configuration")
        return json("200 OK",
            { { "issuer", base }, { "authorization_endpoint", base + "/authorize" },
                { "token_endpoint", base + "/token" }, { "registration_endpoint", base + "/register" },
                { "response_types_supported", QJsonArray { "code" } },
                { "grant_types_supported", QJsonArray { "authorization_code", "refresh_token" } },
                { "code_challenge_methods_supported", QJsonArray { "S256" } },
                { "token_endpoint_auth_methods_supported", QJsonArray { "none" } } });
    return { "404 Not Found", {}, {}, {} };
}

OAuth::Response OAuth::registerClient(const QByteArray &body)
{
    const QJsonObject o = QJsonDocument::fromJson(body).object();
    Client c;
    c.name = o.value("client_name").toString().simplified().left(60);
    if (c.name.isEmpty())
        c.name = tr("A client");
    for (const auto &r : o.value("redirect_uris").toArray()) {
        if (!goodRedirect(r.toString()) || c.redirects.size() >= 10)
            return problem("invalid_redirect_uri", "redirect_uris need https, or http on this computer");
        c.redirects << r.toString();
    }
    if (c.redirects.isEmpty())
        return problem("invalid_redirect_uri", "redirect_uris is missing");
    // Anybody can register: those that never signed in make room first.
    if (m_clients.size() >= kMostClients)
        m_clients.removeIf([this](auto it) {
            for (const Grant &g : m_refresh)
                if (g.client == it.key())
                    return false;
            return true;
        });
    if (m_clients.size() >= kMostClients)
        return problem("temporarily_unavailable", "too many clients", "503 Service Unavailable");
    const QString id = QString::fromLatin1(randomSecret());
    m_clients.insert(id, c);
    return json("201 Created",
        { { "client_id", id }, { "client_name", c.name }, { "redirect_uris", QJsonArray::fromStringList(c.redirects) },
            { "grant_types", QJsonArray { "authorization_code", "refresh_token" } },
            { "response_types", QJsonArray { "code" } }, { "token_endpoint_auth_method", "none" } });
}

OAuth::Response OAuth::page(const QHash<QString, QString> &ask, const QString &note, const QByteArray &status) const
{
    QString hidden;
    for (const char *key : { "client_id", "redirect_uri", "state", "code_challenge", "code_challenge_method", "response_type", "scope", "resource" })
        if (ask.contains(QLatin1String(key)))
            hidden += QStringLiteral("<input type=\"hidden\" name=\"%1\" value=\"%2\">")
                          .arg(QLatin1String(key), ask.value(QLatin1String(key)).toHtmlEscaped());
    const QUrl back(ask.value("redirect_uri"));
    const QString html = QStringLiteral(
        "<!doctype html><html><head><meta charset=\"utf-8\"><meta name=\"viewport\" content=\"width=device-width\">"
        "<title>WiderPro</title><style>body{font:16px system-ui,sans-serif;background:#1b1b1d;color:#e9e9ec;display:grid;"
        "place-items:center;min-height:100vh;margin:0}main{max-width:22rem;padding:2rem;background:#26262a;border-radius:14px}"
        "h1{font-size:1.25rem;margin:0 0 .6rem}p{line-height:1.45;color:#b9b9c2}input[name=pin]{font-size:1.6rem;letter-spacing:.15em;"
        "width:100%;box-sizing:border-box;padding:.6rem;border-radius:10px;border:1px solid #55555e;background:#1b1b1d;color:inherit;"
        "text-align:center}button{margin-top:1rem;width:100%;padding:.8rem;border:0;border-radius:10px;background:#5aa9f0;color:#08131d;"
        "font-size:1rem;font-weight:600}.note{color:#ffb27a}</style></head><body><main><h1>%1</h1><p>%2</p>%3"
        "<form method=\"post\" action=\"/authorize\">%4<input name=\"pin\" inputmode=\"numeric\" autocomplete=\"off\" "
        "maxlength=\"9\" autofocus aria-label=\"%5\"><button>%6</button></form></main></body></html>")
                             .arg(tr("Connect to WiderPro?"),
                                 tr("%1 wants to draw in WiderPro on your computer, and to read and save pictures in the MCP folder. "
                                    "It will return to %2.")
                                     .arg(QStringLiteral("<b>%1</b>").arg(m_clients.value(ask.value("client_id")).name.toHtmlEscaped()),
                                         back.host().toHtmlEscaped()),
                                 note.isEmpty() ? QString() : QStringLiteral("<p class=\"note\">%1</p>").arg(note.toHtmlEscaped()),
                                 hidden, tr("Code"), tr("Connect"));
    QString text = html;
    text.replace(QStringLiteral("<form method"), QStringLiteral("<p>%1</p><form method").arg(tr("Type the code that WiderPro shows under MCP Settings.").toHtmlEscaped()));
    // Browsers hold the redirect that follows the form to the same rule.
    const QByteArray origin = back.scheme().toLatin1() + "://" + back.host(QUrl::FullyEncoded).toLatin1()
        + (back.port() > 0 ? ":" + QByteArray::number(back.port()) : QByteArray());
    return { status, "text/html; charset=utf-8", text.toUtf8(),
        { { "Content-Security-Policy", "default-src 'none'; style-src 'unsafe-inline'; form-action 'self' " + origin + "; frame-ancestors 'none'; base-uri 'none'" },
            { "X-Frame-Options", "DENY" }, { "Referrer-Policy", "no-referrer" } } };
}

OAuth::Response OAuth::authorize(const Request &r)
{
    QHash<QString, QString> ask;
    if (!readForm(r.method == "GET" ? r.query : r.body, &ask))
        return problem("invalid_request", "a parameter comes twice");
    const auto client = m_clients.constFind(ask.value("client_id"));
    const QString redirect = ask.value("redirect_uri");
    // Without a known place to go back to, nobody is sent anywhere.
    if (client == m_clients.cend() || !client->redirects.contains(redirect))
        return { "400 Bad Request", "text/plain; charset=utf-8",
            tr("WiderPro does not know this client or its address. Remove the connection in your application and add it again.").toUtf8(), {} };
    const auto back = [&](const QList<std::pair<QString, QString>> &items) {
        auto all = items;
        if (ask.contains("state"))
            all.emplaceBack(QStringLiteral("state"), ask.value("state"));
        return Response { "302 Found", {}, {}, { { "Location", withQuery(redirect, all) } } };
    };
    if (ask.value("response_type") != QLatin1String("code"))
        return back({ { "error", "unsupported_response_type" } });
    if (ask.value("code_challenge_method") != QLatin1String("S256") || ask.value("code_challenge").size() != 43)
        return back({ { "error", "invalid_request" }, { "error_description", "PKCE with S256 is required" } });
    if (const QString resource = ask.value("resource"); !resource.isEmpty() && resource != QString::fromLatin1(m_base)
        && resource != QString::fromLatin1(m_base + "/") && resource != QString::fromLatin1(m_base + "/mcp"))
        return back({ { "error", "invalid_target" } });
    if (r.method == "GET")
        return page(ask, {});

    if (m_locked.isValid() && now() < m_locked)
        return page(ask, tr("Too many wrong codes. Wait a minute, then use the new code in WiderPro."), "429 Too Many Requests");
    QString pin;
    for (const QChar c : ask.value("pin"))
        if (c.isDigit())
            pin += c;
    if (pin != QString(m_code).remove(QLatin1Char(' '))) {
        if (++m_wrong >= kMostWrong) {
            m_locked = now().addSecs(60);
            renewCode();
        }
        return page(ask, tr("That is not the code that WiderPro shows."), "403 Forbidden");
    }
    renewCode(); // Good for one sign-in
    const QByteArray code = randomSecret();
    m_codes.insert(hashed(code), { client.key(), redirect, ask.value("code_challenge").toLatin1(), now().addSecs(kCodeSeconds) });
    return back({ { "code", QString::fromLatin1(code) } });
}

OAuth::Response OAuth::grant(const QString &client)
{
    const QByteArray access = randomSecret(), refresh = randomSecret();
    m_access.insert(hashed(access), { client, now().addSecs(kAccessSeconds) });
    m_refresh.insert(hashed(refresh), { client, {}, {}, now().addSecs(kRefreshSeconds) });
    store();
    Response out = json("200 OK",
        { { "access_token", QString::fromLatin1(access) }, { "token_type", "Bearer" }, { "expires_in", kAccessSeconds },
            { "refresh_token", QString::fromLatin1(refresh) } });
    out.headers.emplaceBack("Pragma", "no-cache");
    return out;
}

OAuth::Response OAuth::token(const QByteArray &body)
{
    QHash<QString, QString> ask;
    if (!readForm(body, &ask))
        return problem("invalid_request", "a parameter comes twice");
    const QString type = ask.value("grant_type");
    if (type == QLatin1String("authorization_code")) {
        // Taken out first: a code works once, whatever comes of it.
        const auto it = m_codes.find(hashed(ask.value("code").toLatin1()));
        if (it == m_codes.end())
            return problem("invalid_grant", "unknown or used code");
        const Grant g = *it;
        m_codes.erase(it);
        const QByteArray proof = QCryptographicHash::hash(ask.value("code_verifier").toLatin1(), QCryptographicHash::Sha256)
                                     .toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals);
        if (g.client != ask.value("client_id") || g.redirect != ask.value("redirect_uri") || g.challenge != proof)
            return problem("invalid_grant", "the code belongs to another request");
        const Response out = grant(g.client);
        if (signedIn)
            signedIn(m_clients.value(g.client).name);
        return out;
    }
    if (type == QLatin1String("refresh_token")) {
        const auto it = m_refresh.find(hashed(ask.value("refresh_token").toLatin1()));
        if (it == m_refresh.end() || (ask.contains("client_id") && it->client != ask.value("client_id")))
            return problem("invalid_grant", "unknown refresh token");
        const QString client = it->client;
        m_refresh.erase(it); // Each is used once and replaced
        return grant(client);
    }
    return problem("unsupported_grant_type", "authorization_code or refresh_token");
}

} // namespace wp::agent
