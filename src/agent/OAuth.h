#pragma once

#include <QByteArray>
#include <QDateTime>
#include <QHash>
#include <QList>
#include <QString>
#include <QStringList>

#include <functional>
#include <utility>

class QJsonObject;

namespace wp::agent {

QByteArray randomSecret(); // 256 bits, URL-safe

// Sign-in for clients that reach WiderPro from the internet, the way chat
// applications expect it (OAuth 2.1 with PKCE and client registration, as the
// MCP specification describes). The person proves to be at this computer by
// typing a code that WiderPro shows. No sockets in here: a request comes in,
// an answer goes out.
class OAuth {
public:
    struct Request {
        QByteArray method, path, query, type, body;
    };
    struct Response {
        QByteArray status; // "200 OK"
        QByteArray type; // Of the body
        QByteArray body;
        QList<std::pair<QByteArray, QByteArray>> headers;
    };

    explicit OAuth(QByteArray store = {}); // What `save` was given last time

    // The address that clients use, such as "https://example.trycloudflare.com".
    void setBase(const QByteArray &base) { m_base = base; }
    QByteArray base() const { return m_base; }

    static bool handles(const QByteArray &path);
    Response handle(const Request &request);

    // The name of the client that holds this access token; empty: none.
    QString client(const QByteArray &token) const;
    QByteArray challenge() const; // For a 401 answer: where to sign in

    QString code() const { return m_code; } // To be typed on the page, "482 913"
    void renewCode();
    QStringList connected() const; // Names of clients that may come back
    void revokeAll();

    std::function<void(const QByteArray &)> save; // Only hashes of secrets
    std::function<void(const QString &)> signedIn; // A client was let in
    std::function<QDateTime()> now = []() { return QDateTime::currentDateTimeUtc(); };

private:
    struct Client {
        QString name;
        QStringList redirects;
    };
    struct Grant { // A code on its way, or a refresh token
        QString client;
        QString redirect;
        QByteArray challenge;
        QDateTime until;
    };
    struct Access {
        QString client;
        QDateTime until;
    };

    Response json(const QByteArray &status, const QJsonObject &body) const;
    Response problem(const char *error, const QString &text, const QByteArray &status = "400 Bad Request") const;
    Response page(const QHash<QString, QString> &ask, const QString &note, const QByteArray &status = "200 OK") const;
    Response metadata(const QByteArray &path) const;
    Response registerClient(const QByteArray &body);
    Response authorize(const Request &request);
    Response token(const QByteArray &body);
    Response grant(const QString &client);
    void store() const;
    void tidy();

    QByteArray m_base;
    QString m_code;
    int m_wrong = 0;
    QDateTime m_locked;
    QHash<QString, Client> m_clients;
    QHash<QByteArray, Grant> m_codes, m_refresh; // By the hash of the secret
    QHash<QByteArray, Access> m_access;
};

} // namespace wp::agent
