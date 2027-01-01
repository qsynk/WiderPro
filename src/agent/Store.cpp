#include "agent/Store.h"

#include "core/Scene.h"
#include "io/export/AnimatedImage.h"
#include "render/Renderer.h"

#include <QBuffer>
#include <QCryptographicHash>
#include <QDataStream>
#include <QDateTime>
#include <QtEndian>
#include <QFile>
#include <QThread>
#include <QFileInfo>
#include <QSqlError>
#include <QSqlQuery>
#include <QUuid>

namespace wp::agent {
namespace {
    QByteArray pack(const QByteArray &bytes)
    {
        return bytes.isEmpty() ? QByteArray("") : qCompress(bytes, 1);
    }
    QByteArray unpack(const QByteArray &bytes)
    {
        return bytes.isEmpty() ? QByteArray() : qUncompress(bytes);
    }
    QByteArray sha(const QByteArray &data)
    {
        return QCryptographicHash::hash(data, QCryptographicHash::Sha256);
    }
}

// A file that was just written can be held for a moment by a virus scanner, an
// indexer or the connection that is closing. Waiting a little is then all that
// is needed; a file that is no recording fails at once.
bool Store::openFile(const QString &path)
{
    QElapsedTimer trying;
    trying.start();
    for (;;) {
        QSqlError error;
        if (m_db.open()) {
            QSqlQuery q(m_db);
            if (q.exec("PRAGMA trusted_schema=OFF") && (m_writing || q.exec("SELECT created FROM meta LIMIT 1")))
                return true;
            error = q.lastError();
        } else {
            error = m_db.lastError();
        }
        m_error = error.text();
        m_db.close();
        // Busy, cannot open, input/output, read-only, protocol
        static const QList<int> passing { 5, 10, 14, 8, 15 };
        if (!passing.contains(error.nativeErrorCode().toInt() & 0xff) || trying.elapsed() > 4000
            || !QFileInfo::exists(path))
            return false;
        QThread::msleep(50);
    }
}

Store::Store(const QString &path, bool create)
    : m_writing(create)
{
    if (!QSqlDatabase::isDriverAvailable("QSQLITE")) {
        m_error = QStringLiteral("no SQLite driver");
        return;
    }
    if (create) {
        QFile f(path);
        if (!f.open(QIODevice::NewOnly | QIODevice::WriteOnly)) {
            m_error = f.errorString();
            return;
        }
        f.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    }
    m_db = QSqlDatabase::addDatabase("QSQLITE", QUuid::createUuid().toString());
    if (!create)
        m_db.setConnectOptions("QSQLITE_OPEN_READONLY");
    m_db.setDatabaseName(path);
    if (!openFile(path))
        return;
    QSqlQuery q(m_db);
    if (create) {
        if (!q.exec("PRAGMA journal_mode=WAL") || !q.exec("PRAGMA synchronous=FULL")
            || !q.exec("CREATE TABLE meta(consent INTEGER,created TEXT)")
            || !q.exec("INSERT INTO meta VALUES(1,datetime('now'))")
            || !q.exec("CREATE TABLE images(id BLOB PRIMARY KEY,bytes BLOB) WITHOUT ROWID")
            || !q.exec("CREATE TABLE steps(n INTEGER PRIMARY KEY,frame INTEGER,undo_idx INTEGER,ms "
                       "INTEGER,ai INTEGER,checkpoint INTEGER,action TEXT,delta BLOB,digest "
                       "BLOB,pen BLOB,phase TEXT,image BLOB)")
            || !q.exec("CREATE INDEX checkpoints ON steps(n) WHERE checkpoint=1")) {
            m_error = q.lastError().text();
            return;
        }
        m_timer.setInterval(1000);
        m_timer.setTimerType(Qt::PreciseTimer);
        connect(&m_timer, &QTimer::timeout, this, [this] { flush(); });
        m_timer.start();
    }
    if (created().isEmpty() || !q.exec("SELECT coalesce(max(n),0) FROM steps") || !q.next()) {
        m_error = q.lastError().text();
        return;
    }
    m_count = m_saved = q.value(0).toInt();
    m_good = true;
}

Store::~Store()
{
    if (!m_db.isValid())
        return;
    flush();
    if (m_writing && m_db.isOpen()) {
        // A finished recording is one file, which can be copied and read
        // without the two that go with it while it is written.
        QSqlQuery q(m_db);
        q.exec("PRAGMA journal_mode=DELETE");
    }
    auto name = m_db.connectionName();
    m_db.close();
    m_db = { };
    QSqlDatabase::removeDatabase(name);
}
QString Store::created() const
{
    if (!m_db.isOpen())
        return { };
    QSqlQuery q(m_db);
    return q.exec("SELECT created FROM meta WHERE consent=1") && q.next() ? q.value(0).toString()
                                                                          : QString();
}
bool Store::fail()
{
    if (m_error.isEmpty())
        m_error = m_db.lastError().text();
    if (m_pending)
        m_db.rollback();
    m_pending = m_good = false;
    return false;
}
bool Store::flush()
{
    if (!m_good)
        return false;
    if (m_pending && !m_db.commit())
        return fail();
    m_pending = false;
    m_saved = m_count;
    return true;
}
bool Store::append(const Step &s, const Scene *picture, const QString &phase)
{
    if (!m_good || !m_writing || s.number != m_count + 1)
        return false;
    if (!m_pending && !m_db.transaction())
        return fail();
    if (!m_pending)
        m_since.start();
    m_pending = true;
    QSqlQuery q(m_db);
    const auto keep = [&](const QByteArray &id, const QByteArray &bytes) {
        q.prepare("INSERT OR IGNORE INTO images VALUES(?,?)");
        q.addBindValue(id);
        q.addBindValue(bytes);
        return q.exec();
    };
    for (auto it = s.blobs.cbegin(); it != s.blobs.cend(); ++it)
        if (!keep(it.key(), it.value()))
            return fail();
    QByteArray image;
    if (picture && (s.checkpoint || !s.pen.isEmpty())) {
        double scale = s.checkpoint ? 1. : 512. / qMax(picture->width, picture->height);
        auto frame = Renderer::renderFrame(*picture, s.frame, scale);
        QBuffer buffer;
        buffer.open(QIODevice::WriteOnly);
        if (frame.isNull())
            return fail();
        if (s.checkpoint || !io::writeStillWebp(buffer, frame)) {
            buffer.buffer().clear();
            buffer.seek(0);
            if (!frame.save(&buffer, "PNG"))
                return fail();
        }
        image = sha(buffer.data());
        if (!keep(image, buffer.data()))
            return fail();
    }
    q.prepare("INSERT INTO steps VALUES(?,?,?,?,?,?,?,?,?,?,?,?)");
    q.addBindValue(s.number);
    q.addBindValue(s.frame);
    q.addBindValue(s.undo);
    q.addBindValue(s.ms);
    q.addBindValue(int(s.ai));
    q.addBindValue(int(s.checkpoint));
    q.addBindValue(s.action);
    q.addBindValue(pack(s.delta));
    q.addBindValue(s.hash);
    q.addBindValue(pack(s.pen));
    q.addBindValue(phase);
    q.addBindValue(image);
    if (!q.exec())
        return fail();
    ++m_count;
    // The timer does not come while many steps wait for this thread.
    return !(s.checkpoint || m_since.elapsed() > 1000) || flush();
}
int Store::count() const
{
    return m_good ? m_count : 0;
}
int Store::checkpoint(int n) const
{
    if (!m_good)
        return 0;
    QSqlQuery q(m_db);
    q.prepare("SELECT max(n) FROM steps WHERE checkpoint=1 AND n<=?");
    q.addBindValue(n);
    return q.exec() && q.next() ? q.value(0).toInt() : 0;
}
Step Store::read(int n, QString *phase) const
{
    if (!m_good)
        return { };
    QSqlQuery q(m_db);
    q.prepare("SELECT frame,undo_idx,ms,ai,checkpoint,action,delta,digest,pen,phase FROM steps "
              "WHERE n=?");
    q.addBindValue(n);
    if (!q.exec() || !q.next())
        return { };
    Step s;
    s.number = n;
    s.frame = q.value(0).toInt();
    s.undo = q.value(1).toInt();
    s.ms = q.value(2).toLongLong();
    s.ai = q.value(3).toBool();
    s.checkpoint = q.value(4).toBool();
    s.action = q.value(5).toString();
    s.delta = unpack(q.value(6).toByteArray());
    s.hash = q.value(7).toByteArray();
    s.pen = unpack(q.value(8).toByteArray());
    if (phase)
        *phase = q.value(9).toString();
    return s;
}
bool Store::forEach(
    int first, const std::function<bool(const Step &, const QString &, bool)> &take) const
{
    if (!m_good)
        return false;
    QSqlQuery q(m_db);
    q.setForwardOnly(true);
    q.prepare("SELECT n,frame,undo_idx,ms,ai,checkpoint,action,delta,digest,pen,phase FROM steps "
              "WHERE n>=? ORDER BY n");
    q.addBindValue(first);
    if (!q.exec())
        return false;
    while (q.next()) {
        Step s;
        s.number = q.value(0).toInt();
        s.frame = q.value(1).toInt();
        s.undo = q.value(2).toInt();
        s.ms = q.value(3).toLongLong();
        s.ai = q.value(4).toBool();
        s.checkpoint = q.value(5).toBool();
        s.action = q.value(6).toString();
        const auto delta = q.value(7).toByteArray(), pen = q.value(9).toByteArray();
        s.delta = unpack(delta);
        s.hash = q.value(8).toByteArray();
        s.pen = unpack(pen);
        const bool whole = (delta.isEmpty() || !s.delta.isEmpty()) && (pen.isEmpty() || !s.pen.isEmpty());
        if (!take(s, q.value(10).toString(), whole))
            return true;
    }
    return !q.lastError().isValid();
}
bool Store::seek(Replay &r, int n) const
{
    if (n <= 0 || n > count())
        return false;
    int first = checkpoint(n);
    if (!first)
        return false;
    r.setSource([this](const QByteArray &id) { return picture(id); });
    if (r.number() >= first && r.number() < n)
        first = r.number() + 1;
    for (int i = first; i <= n; ++i)
        if (!r.apply(read(i)))
            return false;
    return true;
}
QByteArray Store::picture(const QByteArray &id) const
{
    if (!m_good)
        return { };
    QSqlQuery q(m_db);
    q.prepare("SELECT bytes FROM images WHERE id=?");
    q.addBindValue(id);
    return q.exec() && q.next() ? q.value(0).toByteArray() : QByteArray();
}
qint64 Store::drawingTime() const
{
    QSqlQuery q(m_db);
    return m_good && q.exec("SELECT sum(min(max(ms,0),5000)) FROM steps") && q.next() ? q.value(0).toLongLong() : 0;
}
QVector<StepInfo> Store::index() const
{
    if (!m_good)
        return {};
    // A pen sample is this long before compression; the compressed form starts
    // with the length it had.
    static const qsizetype sample = [] {
        QByteArray bytes;
        QDataStream out(&bytes, QIODevice::WriteOnly);
        out.setVersion(QDataStream::Qt_6_5);
        out << QPointF() << QPointF() << 0.f << 0.f << 0.f << 0.f << 0.f << false << false << 0 << 0
            << 0 << qint64(0);
        return bytes.size();
    }();
    QVector<StepInfo> out(m_count);
    QSqlQuery q(m_db);
    q.setForwardOnly(true);
    if (!q.exec("SELECT n,ms,frame,checkpoint,ai,length(delta),substr(pen,1,4) FROM steps ORDER BY n"))
        return {};
    while (q.next()) {
        const int n = q.value(0).toInt();
        if (n < 1 || n > m_count)
            continue;
        StepInfo &step = out[n - 1];
        step.ms = q.value(1).toLongLong();
        step.frame = q.value(2).toInt();
        step.checkpoint = q.value(3).toBool();
        step.ai = q.value(4).toBool();
        step.changes = q.value(5).toLongLong() > 0;
        const auto head = q.value(6).toByteArray();
        if (head.size() == 4)
            step.penSamples = int(std::min<quint32>(qFromBigEndian<quint32>(head.constData()) / sample, 1000000));
    }
    return out;
}
QByteArray Store::lastPicture(int number) const
{
    if (!m_good)
        return {};
    // Backwards along the steps, so that only the last few are looked at.
    QSqlQuery q(m_db);
    q.prepare("SELECT bytes FROM images WHERE id=(SELECT image FROM steps WHERE n<=? AND length(image)>0 "
              "ORDER BY n DESC LIMIT 1)");
    q.addBindValue(number);
    return q.exec() && q.next() ? q.value(0).toByteArray() : QByteArray();
}
bool Store::hasSnapshot(int n) const
{
    QSqlQuery q(m_db);
    q.prepare("SELECT length(image)>0 FROM steps WHERE n=?");
    q.addBindValue(n);
    return m_good && q.exec() && q.next() && q.value(0).toBool();
}
QByteArray Store::snapshot(int n) const
{
    if (!m_good)
        return { };
    QSqlQuery q(m_db);
    q.prepare("SELECT id,bytes FROM images JOIN steps ON id=image WHERE n=?");
    q.addBindValue(n);
    if (!q.exec() || !q.next())
        return { };
    auto data = q.value(1).toByteArray();
    return sha(data) == q.value(0).toByteArray() ? data : QByteArray();
}
}
