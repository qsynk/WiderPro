#include "agent/Tunnel.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QSysInfo>
#include <QtNetwork/QNetworkReply>

namespace wp::agent {

namespace {

#ifdef Q_OS_WIN
    constexpr auto kFile = "cloudflared.exe";
#else
    constexpr auto kFile = "cloudflared";
#endif

    // What the publisher calls the program for this computer; empty: none that
    // is a single file.
    QString assetName()
    {
#if defined(Q_OS_WIN)
        return QStringLiteral("cloudflared-windows-amd64.exe"); // Also runs on ARM
#elif defined(Q_OS_LINUX)
        return QSysInfo::currentCpuArchitecture().startsWith(QLatin1String("arm"))
            ? QStringLiteral("cloudflared-linux-arm64")
            : QStringLiteral("cloudflared-linux-amd64");
#else
        return {};
#endif
    }

} // namespace

Tunnel::Tunnel(QObject *parent)
    : QObject(parent)
{
    m_process.setProcessChannelMode(QProcess::MergedChannels);
    connect(&m_process, &QProcess::readyRead, this, &Tunnel::readOutput);
    connect(&m_process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart)
            set(State::Failed, tr("The tunnel program could not be started."));
    });
    connect(&m_process, &QProcess::finished, this, [this]() {
        if (m_state == State::Starting || m_state == State::On)
            set(State::Failed, tr("The tunnel ended. %1").arg(m_lastLine.left(200)));
    });
}

Tunnel::~Tunnel()
{
    disconnect(&m_process, nullptr, this, nullptr);
    stop();
}

QString Tunnel::downloaded()
{
    return QDir(QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)).filePath(QLatin1String(kFile));
}

QString Tunnel::program()
{
    if (!s_program.isEmpty())
        return s_program;
    for (const QString &path : { QDir(QCoreApplication::applicationDirPath()).filePath(QLatin1String(kFile)), downloaded() })
        if (QFileInfo(path).isExecutable())
            return path;
    return QStandardPaths::findExecutable(QStringLiteral("cloudflared"));
}

void Tunnel::set(State state, const QString &problem)
{
    m_state = state;
    m_problem = problem;
    if (state != State::On)
        m_url.clear();
    emit changed();
}

QString Tunnel::findAddress(const QString &line)
{
    // The program also prints links to its documentation.
    static const QRegularExpression address(QStringLiteral("https://[a-z0-9]+(?:-[a-z0-9]+)+\\.trycloudflare\\.com(?![a-z0-9.-])"));
    return address.match(line).captured(0);
}

void Tunnel::start(quint16 port, const QString &host, const QString &token)
{
    stop();
    const QString path = program();
    if (path.isEmpty())
        return set(State::Missing);
    m_host = token.isEmpty() ? QString() : host.trimmed();
    QStringList args { "tunnel", "--no-autoupdate" };
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    if (token.isEmpty()) {
        args << "--url" << QStringLiteral("http://127.0.0.1:%1").arg(port);
        // Settings of other tunnels of the user would be mixed in.
        args << "--config" << QDir::toNativeSeparators(QProcess::nullDevice());
    } else {
        // Not as an argument, which other programs could read.
        env.insert(QStringLiteral("TUNNEL_TOKEN"), token.trimmed());
        args << "run";
    }
    m_process.setProcessEnvironment(env);
    m_lastLine.clear();
    set(State::Starting);
    m_process.start(path, args);
}

void Tunnel::stop()
{
    if (m_reply)
        m_reply->abort();
    if (m_state != State::Off)
        set(State::Off);
    if (m_process.state() != QProcess::NotRunning) {
        m_process.terminate();
#ifdef Q_OS_WIN
        m_process.kill(); // A program without a window does not hear the other
#endif
        if (!m_process.waitForFinished(1500)) {
            m_process.kill();
            m_process.waitForFinished(1000);
        }
    }
}

void Tunnel::readOutput()
{
    while (m_process.canReadLine()) {
        const QString line = QString::fromUtf8(m_process.readLine()).trimmed();
        if (!line.isEmpty())
            m_lastLine = line;
        if (m_state != State::Starting)
            continue;
        if (m_host.isEmpty()) {
            if (const QString url = findAddress(line); !url.isEmpty()) {
                m_url = url;
                set(State::On);
            }
        } else if (line.contains(QLatin1String("Registered tunnel connection"))) {
            m_url = QStringLiteral("https://") + m_host;
            set(State::On);
        }
    }
}

// ---- Getting the program -------------------------------------------------------------

void Tunnel::fetch(const QUrl &url, const std::function<void(QNetworkReply *)> &done)
{
    QNetworkRequest request(url);
    request.setHeader(QNetworkRequest::UserAgentHeader, "WiderPro");
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setTransferTimeout(30000);
    m_reply = m_network.get(request);
    connect(m_reply, &QNetworkReply::finished, this, [this, reply = m_reply.data(), done]() {
        reply->deleteLater();
        if (m_state != State::Loading)
            return; // Stopped
        if (reply->error() != QNetworkReply::NoError)
            return set(State::Failed, tr("The download failed: %1").arg(reply->errorString()));
        done(reply);
    });
}

void Tunnel::download()
{
    const QString asset = assetName();
    if (asset.isEmpty())
        return set(State::Failed, tr("Please install cloudflared, then try again."));
    m_percent = 0;
    set(State::Loading);
    // The list of files names the checksum of each.
    fetch(QUrl(QStringLiteral("https://api.github.com/repos/cloudflare/cloudflared/releases/latest")), [this, asset](QNetworkReply *list) {
        QUrl url;
        QByteArray sum;
        for (const auto &v : QJsonDocument::fromJson(list->readAll()).object().value("assets").toArray())
            if (const QJsonObject o = v.toObject(); o.value("name").toString() == asset) {
                url = QUrl(o.value("browser_download_url").toString());
                sum = o.value("digest").toString().toLatin1();
            }
        if (url.host() != QLatin1String("github.com") || url.scheme() != QLatin1String("https") || !sum.startsWith("sha256:"))
            return set(State::Failed, tr("The publisher's list of files could not be read. Please install cloudflared yourself."));
        fetch(url, [this, sum = sum.mid(7)](QNetworkReply *file) {
            const QByteArray data = file->readAll();
            if (QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex() != sum)
                return set(State::Failed, tr("The downloaded file is damaged. Nothing was installed."));
            QDir().mkpath(QFileInfo(downloaded()).absolutePath());
            QSaveFile out(downloaded());
            if (!out.open(QIODevice::WriteOnly) || out.write(data) != data.size() || !out.commit())
                return set(State::Failed, tr("The program could not be saved: %1").arg(out.errorString()));
            QFile::setPermissions(downloaded(), QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
            set(State::Off);
        });
        connect(m_reply, &QNetworkReply::downloadProgress, this, [this](qint64 got, qint64 all) {
            const int now = all > 0 ? int(got * 100 / all) : 0;
            if (now != m_percent) {
                m_percent = now;
                emit changed();
            }
        });
    });
}

} // namespace wp::agent
