#include "agent/Store.h"

#include "core/Scene.h"
#include "io/export/AnimatedImage.h"
#include "render/Renderer.h"

#include <QBuffer>
#include <QCryptographicHash>
#include <QDateTime>
#include <QFile>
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

Store::Store(const QString &path, bool create)
    : m_writing(create)
{
    if (!QSqlDatabase::isDriverAvailable("QSQLITE"))
        return;
    if (create) {
        QFile f(path);
        if (!f.open(QIODevice::NewOnly | QIODevice::WriteOnly))
            return;
        f.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    }
    m_db = QSqlDatabase::addDatabase("QSQLITE", QUuid::createUuid().toString());
    if (!create)
        m_db.setConnectOptions("QSQLITE_OPEN_READONLY");
    m_db.setDatabaseName(path);
    if (!m_db.open())
        return;
    QSqlQuery q(m_db);
    if (!q.exec("PRAGMA trusted_schema=OFF"))
        return;
    if (create) {
        if (!q.exec("PRAGMA journal_mode=WAL") || !q.exec("PRAGMA synchronous=FULL")
            || !q.exec("CREATE TABLE meta(consent INTEGER,created TEXT)")
            || !q.exec("INSERT INTO meta VALUES(1,datetime('now'))")
            || !q.exec("CREATE TABLE images(id BLOB PRIMARY KEY,bytes BLOB) WITHOUT ROWID")
            || !q.exec("CREATE TABLE steps(n INTEGER PRIMARY KEY,frame INTEGER,undo_idx INTEGER,ms "
                       "INTEGER,ai INTEGER,checkpoint INTEGER,action TEXT,delta BLOB,digest "
                       "BLOB,pen BLOB,phase TEXT,image BLOB)")
            || !q.exec("CREATE INDEX checkpoints ON steps(n) WHERE checkpoint=1"))
            return;
        m_timer.setInterval(1000);
        m_timer.setTimerType(Qt::PreciseTimer);
        connect(&m_timer, &QTimer::timeout, this, [this] { flush(); });
        m_timer.start();
    }
    if (created().isEmpty() || !q.exec("SELECT coalesce(max(n),0) FROM steps") || !q.next())
        return;
    m_count = q.value(0).toInt();
    m_good = true;
}

Store::~Store()
{
    if (!m_db.isValid())
        return;
    flush();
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
    return true;
}
bool Store::append(const Step &s, const Scene *picture, const QString &phase)
{
    if (!m_good || !m_writing || s.number != m_count + 1)
        return false;
    if (!m_pending && !m_db.transaction())
        return fail();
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
    return !s.checkpoint || flush();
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
