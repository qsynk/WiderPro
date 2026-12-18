#pragma once
#include "io/package/ZipFile.h"

#include <QFile>
#include <QImage>
#include <QMap>
#include <QSet>
#include <QXmlStreamReader>

#include <atomic>
#include <vector>

namespace wp::io::xfl {
struct Node {
    QString tag;
    QMap<QString, QString> attrs;
    std::vector<Node> children;
    const Node &child(const QString &key) const;
    QString attr(const QString &key) const { return attrs.value(key); }
    double number(const QString &key, double fallback = 0) const;
    int integer(const QString &key, int fallback = 0) const;
};
struct Source {
    const std::atomic_bool *cancel;
    QFile archive;
    ZipReader zip;
    QString root;
    QSet<QString> entries;
    QStringList warnings;
    qint64 bytes = 256LL << 20, pixels = 64000000;
    int nodes = 200000;
    explicit Source(const std::atomic_bool *c)
        : cancel(c)
    {
    }
    void check() const;
    void warn(const QString &s);
    Node open(const QString &path);
    QByteArray read(const QString &name, int limit);
    Node xml(const QByteArray &data);
    QImage image(const Node &item);
};
}
