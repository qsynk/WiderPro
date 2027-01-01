// Sign-in for clients from the internet.

#include "agent/OAuth.h"

#include <QCryptographicHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTest>
#include <QUrl>
#include <QUrlQuery>

using wp::agent::OAuth;

namespace {

const QByteArray kBack = "https://chat.example.org/callback";
const QByteArray kVerifier = "a-long-verifier-that-only-the-client-knows-0123456789";

QByteArray challengeOf(const QByteArray &verifier)
{
    return QCryptographicHash::hash(verifier, QCryptographicHash::Sha256).toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals);
}
QJsonObject object(const OAuth::Response &r) { return QJsonDocument::fromJson(r.body).object(); }
QByteArray header(const OAuth::Response &r, const QByteArray &name)
{
    for (const auto &[key, value] : r.headers)
        if (key == name)
            return value;
    return {};
}
QByteArray form(const QList<std::pair<QByteArray, QByteArray>> &items)
{
    QByteArray out;
    for (const auto &[key, value] : items)
        out += (out.isEmpty() ? "" : "&") + key + "=" + value.toPercentEncoding();
    return out;
}

struct Flow {
    OAuth auth;
    QByteArray client;
    QDateTime time = QDateTime::fromString("2027-01-01T00:00:00Z", Qt::ISODate);

    explicit Flow(const QByteArray &saved = {})
        : auth(saved)
    {
        auth.setBase("https://own.example.com");
        auth.now = [this]() { return time; };
    }
    void registerClient()
    {
        const auto r = auth.handle({ "POST", "/register", {}, "application/json",
            R"({"client_name":"Chat <b>","redirect_uris":["https://chat.example.org/callback"]})" });
        QCOMPARE(r.status, "201 Created");
        client = object(r)["client_id"].toString().toLatin1();
    }
    QList<std::pair<QByteArray, QByteArray>> ask()
    {
        return { { "response_type", "code" }, { "client_id", client }, { "redirect_uri", kBack }, { "state", "x y&z" },
            { "code_challenge", challengeOf(kVerifier) }, { "code_challenge_method", "S256" }, { "resource", "https://own.example.com/mcp" } };
    }
    OAuth::Response submit(const QByteArray &pin)
    {
        auto all = ask();
        all.emplaceBack("pin", pin);
        return auth.handle({ "POST", "/authorize", {}, "application/x-www-form-urlencoded", form(all) });
    }
    QByteArray codeFrom(const OAuth::Response &r) { return QUrlQuery(QUrl::fromEncoded(header(r, "Location"))).queryItemValue("code").toLatin1(); }
    OAuth::Response exchange(const QByteArray &code, const QByteArray &verifier = kVerifier)
    {
        return auth.handle({ "POST", "/token", {}, {}, form({ { "grant_type", "authorization_code" }, { "code", code },
            { "client_id", client }, { "redirect_uri", kBack }, { "code_verifier", verifier } }) });
    }
};

} // namespace

class TestOAuth : public QObject {
    Q_OBJECT
private slots:
    void aChatCanSignIn()
    {
        Flow f;
        const auto about = f.auth.handle({ "GET", "/.well-known/oauth-protected-resource/mcp", {}, {}, {} });
        QCOMPARE(object(about)["resource"].toString(), "https://own.example.com/mcp");
        QVERIFY(f.auth.challenge().contains("https://own.example.com/.well-known/oauth-protected-resource/mcp"));
        const auto server = object(f.auth.handle({ "GET", "/.well-known/oauth-authorization-server", {}, {}, {} }));
        QCOMPARE(server["registration_endpoint"].toString(), "https://own.example.com/register");
        f.registerClient();

        const auto page = f.auth.handle({ "GET", "/authorize", form(f.ask()), {}, {} });
        QCOMPARE(page.status, "200 OK");
        QVERIFY(page.body.contains("Chat &lt;b&gt;") && !page.body.contains("Chat <b>"));
        QVERIFY(page.body.contains("chat.example.org"));
        QVERIFY(!page.body.contains(f.auth.code().toUtf8())); // Only WiderPro shows it
        QVERIFY(header(page, "Content-Security-Policy").contains("form-action 'self' https://chat.example.org"));

        const auto in = f.submit(f.auth.code().toUtf8());
        QCOMPARE(in.status, "302 Found");
        QVERIFY(header(in, "Location").startsWith(kBack + "?code="));
        QCOMPARE(QUrlQuery(QUrl::fromEncoded(header(in, "Location"))).queryItemValue("state", QUrl::FullyDecoded), "x y&z");
        const auto tokens = object(f.exchange(f.codeFrom(in)));
        const QByteArray access = tokens["access_token"].toString().toLatin1();
        QCOMPARE(f.auth.client(access), "Chat <b>");
        QVERIFY(f.auth.client("wrong").isEmpty() && f.auth.client({}).isEmpty());

        f.time = f.time.addSecs(13 * 3600);
        QVERIFY(f.auth.client(access).isEmpty()); // Used up
        const auto again = [&](const QString &refresh) {
            return f.auth.handle({ "POST", "/token", {}, {}, form({ { "grant_type", "refresh_token" }, { "refresh_token", refresh.toLatin1() }, { "client_id", f.client } }) });
        };
        const auto fresh = object(again(tokens["refresh_token"].toString()));
        QVERIFY(!f.auth.client(fresh["access_token"].toString().toLatin1()).isEmpty());
        QCOMPARE(object(again(tokens["refresh_token"].toString()))["error"].toString(), "invalid_grant"); // Once only
        f.auth.revokeAll();
        QVERIFY(f.auth.client(fresh["access_token"].toString().toLatin1()).isEmpty());
        QCOMPARE(object(again(fresh["refresh_token"].toString()))["error"].toString(), "invalid_grant");
    }

    void guessingTheCodeIsStopped()
    {
        Flow f;
        f.registerClient();
        const QString first = f.auth.code();
        const QByteArray wrong = first == "000 000" ? "111111" : "000000";
        for (int i = 0; i < 5; ++i)
            QCOMPARE(f.submit(wrong).status, "403 Forbidden");
        QVERIFY(f.auth.code() != first);
        QCOMPARE(f.submit(f.auth.code().toUtf8()).status, "429 Too Many Requests"); // Even the right one
        f.time = f.time.addSecs(61);
        QCOMPARE(f.submit(f.auth.code().toUtf8()).status, "302 Found");
    }

    void codesAreForOneClientOnceAndSoon()
    {
        Flow f;
        f.registerClient();
        QByteArray code = f.codeFrom(f.submit(f.auth.code().toUtf8()));
        QCOMPARE(object(f.exchange(code, "another verifier"))["error"].toString(), "invalid_grant");
        QCOMPARE(object(f.exchange(code))["error"].toString(), "invalid_grant"); // Burnt by the wrong try
        code = f.codeFrom(f.submit(f.auth.code().toUtf8()));
        QVERIFY(object(f.exchange(code)).contains("access_token"));
        QCOMPARE(object(f.exchange(code))["error"].toString(), "invalid_grant");
        code = f.codeFrom(f.submit(f.auth.code().toUtf8()));
        f.time = f.time.addSecs(121);
        QCOMPARE(object(f.exchange(code))["error"].toString(), "invalid_grant");
    }

    void nobodyIsSentToAnUnknownPlace()
    {
        Flow f;
        f.registerClient();
        auto ask = f.ask();
        ask[2].second = "https://evil.example.net/";
        const auto r = f.auth.handle({ "GET", "/authorize", form(ask), {}, {} });
        QCOMPARE(r.status, "400 Bad Request");
        QVERIFY(header(r, "Location").isEmpty());
        for (const char *bad : { "http://chat.example.org/", "javascript:alert(1)", "https://a.example/#x", "https://u:p@a.example/", "", "ftp://a.example/" }) {
            const QByteArray body = QJsonDocument(QJsonObject { { "redirect_uris", QJsonArray { bad } } }).toJson();
            QCOMPARE(f.auth.handle({ "POST", "/register", {}, {}, body }).status, "400 Bad Request");
        }
        ask = f.ask();
        ask.removeIf([](const auto &i) { return i.first == "code_challenge"; });
        QVERIFY(header(f.auth.handle({ "GET", "/authorize", form(ask), {}, {} }), "Location").contains("error=invalid_request"));
        ask = f.ask();
        ask.last().second = "https://other.example.com/mcp";
        QVERIFY(header(f.auth.handle({ "GET", "/authorize", form(ask), {}, {} }), "Location").contains("error=invalid_target"));
        QCOMPARE(f.auth.handle({ "GET", "/authorize", form(f.ask()) + "&client_id=x", {}, {} }).status, "400 Bad Request");
        QCOMPARE(f.auth.handle({ "GET", "/token", {}, {}, {} }).status, "405 Method Not Allowed");
    }

    void comesBackAfterARestartWithoutKeepingSecrets()
    {
        Flow f;
        QByteArray saved;
        f.auth.save = [&saved](const QByteArray &s) { saved = s; };
        f.registerClient();
        const auto tokens = object(f.exchange(f.codeFrom(f.submit(f.auth.code().toUtf8()))));
        const QByteArray refresh = tokens["refresh_token"].toString().toLatin1();
        QVERIFY(!saved.contains(refresh) && !saved.contains(tokens["access_token"].toString().toLatin1()));
        Flow later(saved);
        QCOMPARE(later.auth.connected(), QStringList { "Chat <b>" });
        const auto r = later.auth.handle({ "POST", "/token", {}, {}, form({ { "grant_type", "refresh_token" }, { "refresh_token", refresh } }) });
        QVERIFY(object(r).contains("access_token"));
    }

    void manyRegistrationsStayBounded()
    {
        Flow f;
        f.registerClient();
        QVERIFY(object(f.exchange(f.codeFrom(f.submit(f.auth.code().toUtf8())))).contains("access_token"));
        const QByteArray known = f.client;
        const QByteArray another = R"({"redirect_uris":["https://a.example/"]})";
        for (int i = 0; i < 200; ++i)
            QCOMPARE(f.auth.handle({ "POST", "/register", {}, {}, another }).status, "201 Created");
        f.client = known; // The one that signed in is still there
        QCOMPARE(f.auth.handle({ "GET", "/authorize", form(f.ask()), {}, {} }).status, "200 OK");
    }
};

QTEST_GUILESS_MAIN(TestOAuth)
#include "tst_agent_oauth.moc"
