#include "XflSource.h"

#include "io/package/Inflate.h"

#include <QBuffer>
#include <QDir>
#include <QImageReader>
#include <QUrl>
#include <QtEndian>

#include <cmath>

namespace wp::io::xfl {
const Node &Node::child(const QString &key) const
{
    static const Node empty;
    for (auto &n : children)
        if (n.tag == key)
            return n;
    return empty;
}
double Node::number(const QString &key, double fallback) const
{
    if (!attrs.contains(key))
        return fallback;
    bool ok;
    double v = attr(key).toDouble(&ok);
    if (!ok || !std::isfinite(v) || std::abs(v) > 1000000)
        throw QObject::tr("Invalid Animate number in %1.").arg(key);
    return v;
}
int Node::integer(const QString &key, int fallback) const
{
    const double v = number(key, fallback);
    if (v != std::floor(v) || v < 0 || v > 100000)
        throw QObject::tr("Invalid Animate index or duration.");
    return int(v);
}
void Source::check() const
{
    if (cancel && cancel->load())
        throw QObject::tr("Import cancelled.");
}
void Source::warn(const QString &s)
{
    if (warnings.size() < 40 && !warnings.contains(s))
        warnings.append(s);
}
static void safe(const QString &name)
{
    if (name.isEmpty() || name.size() > 1024 || name.contains(':') || name.contains('\\')
        || name.contains(QChar::Null) || name.startsWith('/') || QDir::isAbsolutePath(name))
        throw QObject::tr("Unsafe Animate asset path.");
    for (const QString &part : name.split('/'))
        if (part.isEmpty() || part == "." || part == ".." || part.endsWith('.')
            || part.endsWith(' '))
            throw QObject::tr("Invalid Animate path component.");
}
QByteArray Source::read(const QString &name, int limit)
{
    check();
    safe(name);
    QByteArray data;
    limit = int(std::min<qint64>(limit, bytes));
    if (archive.isOpen()) {
        if (!entries.contains(root + name))
            return { };
        QString error;
        if (!zip.readBounded(root + name, &data, limit, &error))
            throw error;
    } else {
        const QFileInfo fi(QDir(root).filePath(name));
        if (!fi.exists())
            return { };
        const auto actual = fi.canonicalFilePath();
        const auto relative = QDir(root).relativeFilePath(actual);
        safe(relative);
        if (actual.isEmpty() || !fi.isFile() || fi.size() > limit)
            throw QObject::tr("Invalid or oversized XFL asset.");
        QFile file(actual);
        if (!file.open(QIODevice::ReadOnly))
            throw file.errorString();
        data = file.read(limit + 1);
        if (data.size() != file.size() || data.size() > limit)
            throw QObject::tr("Could not read XFL asset.");
    }
    bytes -= data.size();
    return data;
}
Node Source::xml(const QByteArray &data)
{
    QXmlStreamReader reader(data);
    reader.setEntityExpansionLimit(64);
    Node rootNode;
    QVector<Node *> stack { &rootNode };
    while (!reader.atEnd()) {
        check();
        auto token = reader.readNext();
        if (token == QXmlStreamReader::DTD || token == QXmlStreamReader::EntityReference)
            throw QObject::tr("DTD and entity declarations are unsupported.");
        if (token == QXmlStreamReader::StartElement) {
            if (--nodes < 0 || stack.size() > 64 || reader.attributes().size() > 128)
                throw QObject::tr("Animate XML exceeds the complexity limit.");
            auto &n = stack.back()->children.emplace_back();
            n.tag = reader.name().toString();
            if (n.tag == "Actionscript" || n.tag == "script" || n.tag == "ActionScript")
                warn(QObject::tr("Embedded scripts were ignored."));
            for (const auto &a : reader.attributes())
                n.attrs.insert(a.name().toString(), a.value().toString());
            stack.append(&n);
        } else if (token == QXmlStreamReader::EndElement)
            stack.removeLast();
    }
    if (reader.hasError() || rootNode.children.size() != 1)
        throw QObject::tr("Invalid Animate XML at line %1.").arg(reader.lineNumber());
    return std::move(rootNode.children.front());
}
Node Source::open(const QString &path)
{
    check();
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        throw file.errorString();
    const auto magic = file.peek(64);
    if (magic.startsWith("PK")) {
        archive.setFileName(path);
        QString error;
        if (!archive.open(QIODevice::ReadOnly) || archive.size() > (512LL << 20))
            throw QObject::tr("Cannot open FLA or archive exceeds 512 MiB.");
        if (!zip.openBounded(&archive, &error))
            throw error;
        QString manifest;
        for (auto entry : zip.names()) {
            check();
            const bool directory = entry.endsWith('/');
            if (directory)
                entry.chop(1);
            safe(entry);
            if (directory)
                continue;
            entries.insert(entry);
            if (entry.section('/', -1) == "DOMDocument.xml") {
                if (!manifest.isEmpty())
                    throw QObject::tr("Multiple Animate documents in one archive.");
                manifest = entry;
            }
        }
        if (manifest.isEmpty())
            throw QObject::tr("No DOMDocument.xml in the archive.");
        root = manifest.left(manifest.lastIndexOf('/') + 1);
        return xml(read("DOMDocument.xml", 16 << 20));
    }
    root = QFileInfo(path).canonicalPath();
    if (QFileInfo(path).suffix().compare("xfl", Qt::CaseInsensitive) == 0
        && (magic.trimmed().startsWith("PROXY-CS") || magic.trimmed().isEmpty()))
        return xml(read("DOMDocument.xml", 16 << 20));
    if (file.size() > (16 << 20) || magic.startsWith(QByteArray::fromHex("d0cf11e0")))
        throw QObject::tr("Legacy binary FLA or oversized XML. Save as an XFL project in Animate.");
    return xml(file.read((16 << 20) + 1));
}
// Common XFL lossless bitmapDataHRef payload (03 05). Each little-endian
// length prefixes another piece of the same zlib stream, not a separate image.
static QImage lossless(const QByteArray &data, Source &source)
{
    const auto invalid = QObject::tr("Damaged or unsupported Animate lossless bitmap.");
    if (data.size() < 26)
        throw invalid;
    auto word = [&](qsizetype at) { return qFromLittleEndian<quint16>(data.constData() + at); };
    int stride = word(2), width = word(4), height = word(6);
    if (!width || !height || stride != width * 4 || height > 16384
        || (source.pixels -= qint64(width) * height) < 0)
        throw invalid;
    const auto expected = qint64(stride) * height;
    QByteArray raw;
    if (data[25] == 1) {
        QByteArray compressed;
        for (qsizetype offset = 26; offset + 2 <= data.size();) {
            source.check();
            auto n = word(offset);
            offset += 2;
            if (!n)
                break;
            if (offset + n > data.size())
                throw invalid;
            compressed.append(data.constData() + offset, n);
            offset += n;
        }
        if (compressed.size() < 6
            || !inflateCapped(compressed.constData(), compressed.size(), expected, &raw))
            throw invalid;
        quint32 a = 1, b = 0;
        for (uchar v : raw) {
            a = (a + v) % 65521;
            b = (b + a) % 65521;
        }
        if ((a | (b << 16))
            != qFromBigEndian<quint32>(compressed.constData() + compressed.size() - 4))
            throw invalid;
    } else if (data[25] == 0)
        raw = data.mid(26);
    if (raw.size() != expected)
        throw invalid;
    QImage image(width, height, QImage::Format_ARGB32_Premultiplied);
    if (image.isNull())
        throw invalid;
    for (int y = 0; y < height; ++y) {
        source.check();
        auto line = reinterpret_cast<QRgb *>(image.scanLine(y));
        auto src = reinterpret_cast<const uchar *>(raw.constData() + y * stride);
        for (int x = 0; x < width; ++x, src += 4) {
            const int alpha = data[24] ? src[0] : 255;
            line[x] = qRgba(std::min<int>(alpha, src[1]), std::min<int>(alpha, src[2]),
                std::min<int>(alpha, src[3]), alpha);
        }
    }
    return image;
}
QImage Source::image(const Node &item)
{
    QByteArray data;
    QString href = QUrl::fromPercentEncoding(item.attr("href").toUtf8());
    if (!href.isEmpty()) {
        safe(href);
        data = read(href.startsWith("LIBRARY/") ? href : "LIBRARY/" + href, 64 << 20);
        if (data.isEmpty() && !href.startsWith("LIBRARY/"))
            data = read(href, 64 << 20);
    }
    if (data.isEmpty() && !item.attr("bitmapDataHRef").isEmpty()) {
        auto bin = item.attr("bitmapDataHRef");
        safe(bin);
        data = read(bin.startsWith("bin/") ? bin : "bin/" + bin, 64 << 20);
    }
    if (data.isEmpty())
        throw QObject::tr("Missing local image for %1.").arg(item.attr("name"));
    if (data.startsWith("\x03\x05"))
        return lossless(data, *this);
    QBuffer buffer(&data);
    buffer.open(QIODevice::ReadOnly);
    const auto type = QImageReader::imageFormat(&buffer);
    if (type != "png" && type != "jpeg" && type != "bmp" && type != "gif")
        throw QObject::tr(
            "Unsupported Animate bitmap encoding in %1. Supply a PNG or JPEG in LIBRARY.")
            .arg(item.attr("name"));
    QImageReader reader(&buffer, type);
    const auto size = reader.size();
    if (size.isEmpty() || size.width() > 16384 || size.height() > 16384
        || (pixels -= qint64(size.width()) * size.height()) < 0)
        throw QObject::tr("Invalid or oversized Animate image.");
    auto image = reader.read();
    if (image.size() != size)
        throw QObject::tr("Cannot decode Animate image.");
    return image;
}
}
