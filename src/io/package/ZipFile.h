#pragma once

// ZIP writer stores entries. Bounded reads can also decode DEFLATE.

#include <QByteArray>
#include <QIODevice>
#include <QString>
#include <QStringList>
#include <QVector>

namespace wp::io {

quint32 crc32Of(const QByteArray &data, quint32 previous = 0);

class ZipWriter {
public:
    explicit ZipWriter(QIODevice *device);
    // Adds a stored entry. Names use '/' separators.
    bool add(const QString &name, const QByteArray &data);
    // Writes the central directory. No more entries after this.
    bool finish();
    QString error() const { return m_error; }
    int count() const { return int(m_entries.size()); }

private:
    struct Entry {
        QByteArray name;
        quint32 crc = 0;
        quint32 size = 0;
        quint32 offset = 0;
        quint16 dosTime = 0;
        quint16 dosDate = 0;
    };
    QIODevice *m_dev;
    QVector<Entry> m_entries;
    QString m_error;
    qint64 m_pos = 0;
    qint64 m_cdBytes = 0;
    bool m_finished = false;
    bool put(const QByteArray &b);
};

class ZipReader {
public:
    // Reads the central directory; the device must stay open and seekable while the reader is used.
    bool open(QIODevice *device, QString *error = nullptr);
    // Strict central/local header checks and bounded DEFLATE for third-party archives.
    bool openBounded(QIODevice *device, QString *error);
    bool readBounded(const QString &name, QByteArray *out, qint64 limit, QString *error) const;
    QStringList names() const;
    bool contains(const QString &name) const;
    // Reads and verifies (CRC-32) one entry.
    bool read(const QString &name, QByteArray *out, QString *error = nullptr) const;

private:
    struct Entry {
        QString name;
        quint16 flags = 0;
        quint16 method = 0;
        quint32 crc = 0;
        quint32 compressedSize = 0;
        quint32 size = 0;
        quint32 localOffset = 0;
    };
    bool openImpl(QIODevice *device, QString *error, bool strict);
    qint64 m_directory = 0;
    QIODevice *m_dev = nullptr;
    QVector<Entry> m_entries;
};

} // namespace wp::io
