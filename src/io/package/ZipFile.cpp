#include "io/package/ZipFile.h"
#include "io/package/Inflate.h"
#include <QSet>

#include <QCoreApplication>
#include <QDate>
#include <QDateTime>
#include <QTime>

#include <algorithm>
#include <array>

namespace wp::io {

namespace {

QString tr(const char *s)
{
    return QCoreApplication::translate("wp::io::Zip", s);
}

const std::array<quint32, 256> &crcTable()
{
    static const std::array<quint32, 256> table = [] {
        std::array<quint32, 256> t {};
        for (quint32 i = 0; i < 256; ++i) {
            quint32 c = i;
            for (int k = 0; k < 8; ++k)
                c = (c & 1) ? (0xedb88320u ^ (c >> 1)) : (c >> 1);
            t[i] = c;
        }
        return t;
    }();
    return table;
}

void le16(QByteArray &b, quint32 v)
{
    b.append(char(v & 0xff));
    b.append(char((v >> 8) & 0xff));
}

void le32(QByteArray &b, quint32 v)
{
    le16(b, v & 0xffff);
    le16(b, v >> 16);
}

quint32 rd16(const QByteArray &b, int p)
{
    return quint32(uchar(b[p])) | (quint32(uchar(b[p + 1])) << 8);
}

quint32 rd32(const QByteArray &b, int p)
{
    return rd16(b, p) | (rd16(b, p + 2) << 16);
}

bool readAt(QIODevice *dev, qint64 pos, qint64 n, QByteArray *out)
{
    if (!dev->seek(pos))
        return false;
    *out = dev->read(n);
    return out->size() == n;
}

} // namespace

quint32 crc32Of(const QByteArray &data, quint32 previous)
{
    const auto &t = crcTable();
    quint32 c = previous ^ 0xffffffffu;
    for (char ch : data)
        c = t[(c ^ uchar(ch)) & 0xff] ^ (c >> 8);
    return c ^ 0xffffffffu;
}

ZipWriter::ZipWriter(QIODevice *device)
    : m_dev(device)
{
}

bool ZipWriter::put(const QByteArray &b)
{
    if (m_dev->write(b) != b.size()) {
        m_error = tr("Could not write the package file.");
        return false;
    }
    m_pos += b.size();
    return true;
}

bool ZipWriter::add(const QString &name, const QByteArray &data)
{
    if (m_finished || !m_error.isEmpty())
        return false;
    // Local header + data, plus room left for the central directory and end record, must
    // all stay below 4 GB: there is no ZIP64 support.
    const qint64 nameLen = name.toUtf8().size();
    const qint64 cdSoFar = m_cdBytes + 46 + nameLen;
    if (nameLen > 0xffff || data.size() >= qint64(0xffffffffu)
        || m_pos + 30 + nameLen + data.size() + cdSoFar + 22 >= qint64(0xffffffffu)
        || m_entries.size() >= 65534) {
        m_error = tr("The package is too large for the ZIP format.");
        return false;
    }
    Entry e;
    e.name = name.toUtf8();
    e.crc = crc32Of(data);
    e.size = quint32(data.size());
    e.offset = quint32(m_pos);
    const QDateTime now = QDateTime::currentDateTime();
    e.dosTime = quint16((now.time().hour() << 11) | (now.time().minute() << 5)
        | (now.time().second() / 2));
    e.dosDate = quint16(((std::max(1980, now.date().year()) - 1980) << 9)
        | (now.date().month() << 5) | now.date().day());
    QByteArray h;
    le32(h, 0x04034b50);
    le16(h, 20); // Version needed
    le16(h, 0x0800); // UTF-8 names
    le16(h, 0); // Stored
    le16(h, e.dosTime);
    le16(h, e.dosDate);
    le32(h, e.crc);
    le32(h, e.size);
    le32(h, e.size);
    le16(h, quint32(e.name.size()));
    le16(h, 0);
    h.append(e.name);
    if (!put(h) || !put(data))
        return false;
    m_entries.push_back(e);
    m_cdBytes += 46 + e.name.size();
    return true;
}

bool ZipWriter::finish()
{
    if (m_finished)
        return m_error.isEmpty();
    m_finished = true;
    if (!m_error.isEmpty())
        return false;
    if (m_pos + m_cdBytes + 22 >= qint64(0xffffffffu)) {
        m_error = tr("The package is too large for the ZIP format.");
        return false;
    }
    const quint32 cdStart = quint32(m_pos);
    QByteArray cd;
    for (const Entry &e : m_entries) {
        le32(cd, 0x02014b50);
        le16(cd, 20); // Made by
        le16(cd, 20); // Needed
        le16(cd, 0x0800);
        le16(cd, 0);
        le16(cd, e.dosTime);
        le16(cd, e.dosDate);
        le32(cd, e.crc);
        le32(cd, e.size);
        le32(cd, e.size);
        le16(cd, quint32(e.name.size()));
        le16(cd, 0); // Extra
        le16(cd, 0); // Comment
        le16(cd, 0); // Disk
        le16(cd, 0); // Internal attributes
        le32(cd, 0); // External attributes
        le32(cd, e.offset);
        cd.append(e.name);
    }
    QByteArray end;
    le32(end, 0x06054b50);
    le16(end, 0);
    le16(end, 0);
    le16(end, quint32(m_entries.size()));
    le16(end, quint32(m_entries.size()));
    le32(end, quint32(cd.size()));
    le32(end, cdStart);
    le16(end, 0);
    return put(cd) && put(end) && m_error.isEmpty();
}

bool ZipReader::open(QIODevice *device, QString *error)
{
    return openImpl(device, error, false);
}

bool ZipReader::openBounded(QIODevice *device, QString *error)
{
    return openImpl(device, error, true);
}

bool ZipReader::openImpl(QIODevice *device, QString *error, bool strict)
{
    auto fail = [&](const QString &m) {
        if (error)
            *error = m;
        return false;
    };
    m_dev = device;
    m_entries.clear();
    const qint64 size = device->size();
    if (size < 22)
        return fail(tr("This is not a ZIP package."));
    const qint64 tailLen = std::min<qint64>(size, 22 + 65535);
    QByteArray tail;
    if (!readAt(device, size - tailLen, tailLen, &tail))
        return fail(tr("Could not read the package."));
    int eocd = -1;
    for (int i = int(tail.size()) - 22; i >= 0; --i)
        if (rd32(tail, i) == 0x06054b50) {
            eocd = i;
            break;
        }
    if (eocd < 0)
        return fail(tr("This is not a ZIP package."));
    const int count = int(rd16(tail, eocd + 10));
    const quint32 cdSize = rd32(tail, eocd + 12);
    const quint32 cdOffset = rd32(tail, eocd + 16);
    if (count == 0xffff || cdSize == 0xffffffffu || cdOffset == 0xffffffffu)
        return fail(tr("ZIP64 packages are not supported."));
    m_directory = cdOffset;
    QSet<QString> seen;
    if (strict && (count > 16000 || cdSize > 8 * 1024 * 1024
            || qint64(cdOffset) + cdSize != size - tailLen + eocd
            || eocd + 22 + rd16(tail, eocd + 20) != tail.size()
            || rd32(tail, eocd + 4) != 0 || rd16(tail, eocd + 8) != quint32(count)))
        return fail(tr("Invalid or oversized ZIP directory."));
    QByteArray cd;
    if (!readAt(device, cdOffset, cdSize, &cd))
        return fail(tr("The package directory is damaged."));
    int p = 0;
    for (int i = 0; i < count; ++i) {
        if (p + 46 > cd.size() || rd32(cd, p) != 0x02014b50)
            return fail(tr("The package directory is damaged."));
        Entry e;
        e.flags = quint16(rd16(cd, p + 8));
        e.method = quint16(rd16(cd, p + 10));
        e.crc = rd32(cd, p + 16);
        e.compressedSize = rd32(cd, p + 20);
        e.size = rd32(cd, p + 24);
        const int nlen = int(rd16(cd, p + 28));
        const int elen = int(rd16(cd, p + 30));
        const int clen = int(rd16(cd, p + 32));
        e.localOffset = rd32(cd, p + 42);
        if (p + 46 + nlen > cd.size())
            return fail(tr("The package directory is damaged."));
        e.name = QString::fromUtf8(cd.constData() + p + 46, nlen);
        if (strict && (e.flags & 0x41 || e.localOffset >= cdOffset || nlen > 1024
                || seen.contains(e.name) || e.name.toUtf8() != cd.mid(p + 46, nlen)))
            return fail(tr("Encrypted, duplicate or invalid ZIP entry."));
        if (strict)
            seen.insert(e.name);
        m_entries.push_back(e);
        p += 46 + nlen + elen + clen;
    }
    if (strict && p != cd.size())
        return fail(tr("Incorrect ZIP directory length."));
    return true;
}

QStringList ZipReader::names() const
{
    QStringList n;
    for (const Entry &e : m_entries)
        n << e.name;
    return n;
}

bool ZipReader::contains(const QString &name) const
{
    return std::any_of(m_entries.begin(), m_entries.end(),
        [&](const Entry &e) { return e.name == name; });
}

bool ZipReader::read(const QString &name, QByteArray *out, QString *error) const
{
    return readBounded(name, out, -1, error);
}

bool ZipReader::readBounded(const QString &name, QByteArray *out, qint64 limit, QString *error) const
{
    auto fail = [&](const QString &m) {
        if (error)
            *error = m;
        return false;
    };
    for (const Entry &e : m_entries) {
        if (e.name != name)
            continue;
        if (limit >= 0 && (e.size > limit || e.compressedSize > limit + 65536
                || (e.method != 0 && e.method != 8) || (!e.method && e.size != e.compressedSize)))
            return fail(tr("Oversized or unsupported ZIP entry."));
        if (limit < 0 && e.method != 0)
            return fail(tr("\"%1\" is compressed (method %2), which is not supported. Re-create "
                           "the package with WiderPro.")
                    .arg(name)
                    .arg(e.method));
        QByteArray lh;
        if (!readAt(m_dev, e.localOffset, 30, &lh) || rd32(lh, 0) != 0x04034b50)
            return fail(tr("The entry \"%1\" is damaged.").arg(name));
        const qint64 start = qint64(e.localOffset) + 30 + rd16(lh, 26) + rd16(lh, 28);
        if (limit >= 0) {
            QByteArray local;
            if (rd16(lh, 6) != e.flags || rd16(lh, 8) != e.method
                || start + e.compressedSize > m_directory
                || !readAt(m_dev, qint64(e.localOffset) + 30, rd16(lh, 26), &local)
                || local != e.name.toUtf8()
                || (!(e.flags & 8) && (rd32(lh,14) != e.crc || rd32(lh,18) != e.compressedSize
                    || rd32(lh,22) != e.size)))
                return fail(tr("Mismatched ZIP entry headers."));
        }
        if (e.method == 8) {
            QByteArray compressed;
            if (!readAt(m_dev, start, e.compressedSize, &compressed)
                || !inflateRaw(compressed.constData(), compressed.size(), e.size, out)
                || out->size() != e.size)
                return fail(tr("Invalid compressed ZIP entry."));
        } else if (!readAt(m_dev, start, e.size, out))
            return fail(tr("The entry \"%1\" is truncated.").arg(name));
        if (crc32Of(*out) != e.crc)
            return fail(tr("The entry \"%1\" failed its checksum.").arg(name));
        return true;
    }
    return fail(tr("The package has no entry \"%1\".").arg(name));
}

} // namespace wp::io
