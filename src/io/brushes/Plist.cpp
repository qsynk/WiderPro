#include "io/brushes/Plist.h"

#include <QCoreApplication>
#include <QSet>
#include <QVariantList>
#include <QVariantMap>
#include <QXmlStreamReader>

#include <cmath>
#include <cstring>

namespace wp {

namespace {

    constexpr qint64 kMaxBytes = 16 * 1024 * 1024;
    constexpr int kMaxValues = 200000; // Made in all, however objects are shared
    constexpr int kMaxDepth = 32;

    QString tr(const char *text) { return QCoreApplication::translate("wp::Plist", text); }

    struct Binary {
        const uchar *data;
        qint64 size;
        int offsetSize = 0, refSize = 0;
        quint64 count = 0, table = 0;
        int budget = kMaxValues;
        bool ok = true;
        QSet<quint64> open; // Objects being read, against cycles

        quint64 number(qint64 at, int bytes)
        {
            if (at < 0 || bytes < 0 || bytes > 8 || at > size - bytes) {
                ok = false;
                return 0;
            }
            quint64 v = 0;
            for (int i = 0; i < bytes; ++i)
                v = (v << 8) | data[at + i];
            return v;
        }

        QVariant object(quint64 index, int depth)
        {
            if (!ok || index >= count || depth > kMaxDepth || --budget < 0 || open.contains(index)) {
                ok = false;
                return {};
            }
            qint64 at = qint64(number(qint64(table) + qint64(index) * offsetSize, offsetSize));
            if (!ok || at < 8 || at >= size) {
                ok = false;
                return {};
            }
            const int marker = data[at++];
            const int type = marker >> 4;
            quint64 n = marker & 15;
            if (type == 0x0)
                return n == 8 ? QVariant(false) : n == 9 ? QVariant(true) : QVariant();
            if (type == 0x1) {
                if (n > 4) {
                    ok = false;
                    return {};
                }
                const int bytes = 1 << n;
                return QVariant(qlonglong(number(at + (bytes > 8 ? 8 : 0), std::min(bytes, 8))));
            }
            if (type == 0x2 || type == 0x3) {
                const int bytes = 1 << n;
                if (bytes == 4) {
                    const quint32 bits = quint32(number(at, 4));
                    float f;
                    std::memcpy(&f, &bits, 4);
                    return QVariant(double(f));
                }
                if (bytes == 8) {
                    const quint64 bits = number(at, 8);
                    double d;
                    std::memcpy(&d, &bits, 8);
                    return QVariant(d);
                }
                ok = false;
                return {};
            }
            if (type == 0x8) // A reference into a keyed archive's objects
                return QVariant::fromValue(PlistRef { quint32(number(at, int(n) + 1)) });
            if (n == 15) { // The length follows as an integer object
                if (at >= size || (data[at] >> 4) != 1 || (data[at] & 15) > 3) {
                    ok = false;
                    return {};
                }
                const int bytes = 1 << (data[at] & 15);
                n = number(at + 1, bytes);
                at += 1 + bytes;
            }
            if (!ok || n > quint64(size)) {
                ok = false;
                return {};
            }
            const qint64 left = size - at;
            switch (type) {
            case 0x4:
                if (qint64(n) > left)
                    break;
                return QByteArray(reinterpret_cast<const char *>(data + at), qsizetype(n));
            case 0x5:
            case 0x7:
                if (qint64(n) > left)
                    break;
                return QString::fromUtf8(reinterpret_cast<const char *>(data + at), qsizetype(n));
            case 0x6: {
                if (qint64(n) * 2 > left)
                    break;
                QString s(qsizetype(n), Qt::Uninitialized);
                for (quint64 i = 0; i < n; ++i)
                    s[qsizetype(i)] = QChar(ushort(number(at + qint64(i) * 2, 2)));
                return s;
            }
            case 0xA:
            case 0xC: {
                if (qint64(n) * refSize > left)
                    break;
                QVariantList list;
                open.insert(index);
                for (quint64 i = 0; i < n && ok; ++i)
                    list.push_back(object(number(at + qint64(i) * refSize, refSize), depth + 1));
                open.remove(index);
                return list;
            }
            case 0xD: {
                if (qint64(n) * 2 * refSize > left)
                    break;
                QVariantMap map;
                open.insert(index);
                for (quint64 i = 0; i < n && ok; ++i) {
                    const QString key = object(number(at + qint64(i) * refSize, refSize), depth + 1).toString();
                    map.insert(key, object(number(at + qint64(n + i) * refSize, refSize), depth + 1));
                }
                open.remove(index);
                return map;
            }
            default:
                break;
            }
            ok = false;
            return {};
        }
    };

    QVariant readBinary(const QByteArray &bytes)
    {
        Binary b;
        b.data = reinterpret_cast<const uchar *>(bytes.constData());
        b.size = bytes.size();
        if (b.size < 8 + 32)
            return {};
        const qint64 t = b.size - 32;
        b.offsetSize = b.data[t + 6];
        b.refSize = b.data[t + 7];
        b.count = b.number(t + 8, 8);
        const quint64 top = b.number(t + 16, 8);
        b.table = b.number(t + 24, 8);
        if (b.offsetSize < 1 || b.offsetSize > 8 || b.refSize < 1 || b.refSize > 8 || b.count == 0
            || b.count > quint64(kMaxValues) || b.table >= quint64(b.size)
            || b.count * quint64(b.offsetSize) > quint64(b.size) - b.table)
            return {};
        const QVariant v = b.object(top, 0);
        return b.ok ? v : QVariant();
    }

    QVariant readXmlValue(QXmlStreamReader &xml, int depth, int &budget)
    {
        if (depth > kMaxDepth || --budget < 0) {
            xml.raiseError(QStringLiteral("too deep"));
            return {};
        }
        const auto name = xml.name();
        if (name == QLatin1String("dict")) {
            QVariantMap map;
            QString key;
            while (xml.readNextStartElement()) {
                if (xml.name() == QLatin1String("key"))
                    key = xml.readElementText();
                else
                    map.insert(key, readXmlValue(xml, depth + 1, budget));
            }
            return map;
        }
        if (name == QLatin1String("array")) {
            QVariantList list;
            while (xml.readNextStartElement())
                list.push_back(readXmlValue(xml, depth + 1, budget));
            return list;
        }
        if (name == QLatin1String("true") || name == QLatin1String("false")) {
            const bool v = name == QLatin1String("true");
            xml.skipCurrentElement();
            return v;
        }
        if (name == QLatin1String("integer"))
            return qlonglong(xml.readElementText().trimmed().toLongLong());
        if (name == QLatin1String("real"))
            return xml.readElementText().trimmed().toDouble();
        if (name == QLatin1String("data"))
            return QByteArray::fromBase64(xml.readElementText().toLatin1());
        return xml.readElementText();
    }

    QVariant readXml(const QByteArray &bytes)
    {
        QXmlStreamReader xml(bytes);
        if (!xml.readNextStartElement() || xml.name() != QLatin1String("plist")
            || !xml.readNextStartElement())
            return {};
        int budget = kMaxValues;
        const QVariant v = readXmlValue(xml, 0, budget);
        return xml.hasError() ? QVariant() : v;
    }

    struct Archive {
        QVariantList objects;
        int budget = kMaxValues;
        QSet<quint32> open;

        QVariant resolve(const QVariant &v, int depth)
        {
            if (depth > kMaxDepth || --budget < 0)
                return {};
            if (v.metaType() == QMetaType::fromType<PlistRef>()) {
                const quint32 i = v.value<PlistRef>().index;
                if (i == 0 || i >= quint32(objects.size()) || open.contains(i))
                    return {}; // Object 0 stands for nothing
                open.insert(i);
                const QVariant r = resolve(objects[qsizetype(i)], depth + 1);
                open.remove(i);
                return r;
            }
            if (v.metaType().id() == QMetaType::QVariantList) {
                QVariantList out;
                for (const QVariant &x : v.toList()) {
                    if (budget < 0)
                        break;
                    out.push_back(resolve(x, depth + 1));
                }
                return out;
            }
            if (v.metaType().id() == QMetaType::QVariantMap) {
                const QVariantMap map = v.toMap();
                // Archived collections and strings wrap their contents.
                if (map.contains(QStringLiteral("NS.string")))
                    return resolve(map.value(QStringLiteral("NS.string")), depth + 1);
                if (map.contains(QStringLiteral("NS.data")))
                    return resolve(map.value(QStringLiteral("NS.data")), depth + 1);
                if (map.contains(QStringLiteral("NS.objects"))) {
                    const QVariantList values = map.value(QStringLiteral("NS.objects")).toList();
                    if (!map.contains(QStringLiteral("NS.keys")))
                        return resolve(QVariant(values), depth + 1);
                    const QVariantList keys = map.value(QStringLiteral("NS.keys")).toList();
                    QVariantMap out;
                    for (qsizetype i = 0; i < keys.size() && i < values.size() && budget >= 0; ++i)
                        out.insert(resolve(keys[i], depth + 1).toString(), resolve(values[i], depth + 1));
                    return out;
                }
                QVariantMap out;
                for (auto it = map.begin(); it != map.end() && budget >= 0; ++it)
                    if (it.key() != QLatin1String("$class"))
                        out.insert(it.key(), resolve(it.value(), depth + 1));
                return out;
            }
            return v;
        }
    };

} // namespace

QVariant readPlist(const QByteArray &data, QString *error)
{
    QVariant v;
    if (data.size() <= kMaxBytes)
        v = data.startsWith("bplist00") ? readBinary(data) : readXml(data);
    if (!v.isValid() && error)
        *error = tr("The settings list of the brush is damaged.");
    return v;
}

QVariantMap readArchivedObject(const QByteArray &data, QString *error)
{
    const QVariantMap top = readPlist(data, error).toMap();
    if (!top.contains(QStringLiteral("$objects")))
        return top;
    Archive a;
    a.objects = top.value(QStringLiteral("$objects")).toList();
    const QVariant root = top.value(QStringLiteral("$top")).toMap().value(QStringLiteral("root"));
    return a.resolve(root, 0).toMap();
}

} // namespace wp
