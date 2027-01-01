#pragma once

#include <QByteArray>
#include <QObject>
#include <QPointer>
#include <QProcess>
#include <QString>
#include <QtNetwork/QNetworkAccessManager>

#include <functional>

class QNetworkReply;

namespace wp::agent {

// Gives a port of this computer an address on the internet with Cloudflare's
// program `cloudflared`: a new address each time without an account, or the
// user's own one with the token of a tunnel from their account.
class Tunnel : public QObject {
    Q_OBJECT
public:
    enum class State { Off, Missing, Loading, Starting, On, Failed };
    explicit Tunnel(QObject *parent = nullptr);
    ~Tunnel() override;

    // Of the program, or empty. Beside ours, downloaded by us, or installed.
    static QString program();
    static void setProgram(const QString &path) { s_program = path; } // Tests
    // Loads the program from its publisher and compares its checksum.
    void download();
    // `host` and `token` only for an address of the user's own.
    void start(quint16 port, const QString &host = {}, const QString &token = {});
    void stop();

    State state() const { return m_state; }
    QString url() const { return m_url; } // "https://..." while it is on
    QString problem() const { return m_problem; }
    int percent() const { return m_percent; } // Of the download

    // The address in what the program prints; empty: none in this line.
    static QString findAddress(const QString &line);

signals:
    void changed();

private:
    void set(State state, const QString &problem = {});
    void readOutput();
    void fetch(const QUrl &url, const std::function<void(QNetworkReply *)> &done);
    static QString downloaded();

    static inline QString s_program;
    State m_state = State::Off;
    QString m_url, m_problem, m_host, m_lastLine;
    int m_percent = 0;
    QProcess m_process;
    QNetworkAccessManager m_network;
    QPointer<QNetworkReply> m_reply;
};

} // namespace wp::agent
