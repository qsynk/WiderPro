#include "io/clip/ClipFile.h"

#include "core/Layer.h"

#include <QCoreApplication>
#include <QFile>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QSqlRecord>
#include <QTemporaryFile>
#include <QUuid>
#include <QVariantMap>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <map>
#include <set>

namespace wp::io::clip {

namespace {

QString tr(const char *s)
{
    return QCoreApplication::translate("wp::io::Clip", s);
}

constexpr qint64 kMaxFileSize = Q_INT64_C(2) * 1024 * 1024 * 1024;
constexpr int kMaxChunks = 200000;
constexpr int kMaxCanvasSide = 32768;
constexpr qint64 kMaxCanvasPixels = Q_INT64_C(1) << 27;
constexpr int kMaxLayers = 20000;
constexpr int kMaxDepth = 64;
constexpr int kTile = 256;
constexpr int kTilePixels = kTile * kTile;
constexpr int kMaxTiles = 1 << 16;
constexpr int kMaxRows = 200000;
constexpr int kMaxBlobBytes = 64 * 1024; // Per blob column kept in memory
constexpr qint64 kMaxTableBytes = Q_INT64_C(64) * 1024 * 1024;
constexpr qint64 kMaxKeptPixels = Q_INT64_C(1) << 28; // Cropped layer images kept (1 GiB)
constexpr qint64 kMaxDecodedPixels = Q_INT64_C(1) << 31; // Cumulative decode work

quint32 be32(const char *p)
{
    const auto *u = reinterpret_cast<const unsigned char *>(p);
    return (quint32(u[0]) << 24) | (quint32(u[1]) << 16) | (quint32(u[2]) << 8) | quint32(u[3]);
}

quint64 be64(const char *p)
{
    return (quint64(be32(p)) << 32) | be32(p + 4);
}

quint32 le32(const char *p)
{
    const auto *u = reinterpret_cast<const unsigned char *>(p);
    return (quint32(u[3]) << 24) | (quint32(u[2]) << 16) | (quint32(u[1]) << 8) | quint32(u[0]);
}

QByteArray utf16be(const char *ascii)
{
    QByteArray out;
    for (const char *c = ascii; *c; ++c) {
        out.append('\0');
        out.append(*c);
    }
    return out;
}

// ---- External data ---------------------------------------------------------

struct Extra {
    qint64 offset = 0;
    qint64 size = 0;
};

// CHNKExta: u64 idLen, id, u64 dataSize, data.
bool parseExta(const QByteArray &data, const ClipChunkInfo &c, QByteArray *id, Extra *ex)
{
    const qint64 end = c.offset + c.size;
    qint64 p = c.offset;
    if (end - p < 8)
        return false;
    const quint64 idLen = be64(data.constData() + p);
    p += 8;
    if (idLen == 0 || idLen > 256 || quint64(end - p) < idLen)
        return false;
    *id = data.mid(int(p), int(idLen));
    p += qint64(idLen);
    if (end - p < 8)
        return false;
    const quint64 dataSize = be64(data.constData() + p);
    p += 8;
    if (dataSize > quint64(end - p))
        return false;
    ex->offset = p;
    ex->size = qint64(dataSize);
    return true;
}

// ---- Tiles -----------------------------------------------------------------

struct TileSet {
    int width = 0; // Pixels
    int height = 0;
    int cols = 0;
    int rows = 0;
    QImage image; // ARGB32 (straight alpha), full size
};

// Decodes one decompressed tile into the image at the grid position.
bool placeTile(QImage &img, int tx, int ty, const QByteArray &raw)
{
    const int x0 = tx * kTile, y0 = ty * kTile;
    if (x0 >= img.width() || y0 >= img.height())
        return false;
    const int w = std::min(kTile, img.width() - x0), h = std::min(kTile, img.height() - y0);
    const auto *src = reinterpret_cast<const unsigned char *>(raw.constData());
    const qint64 n = raw.size();
    for (int y = 0; y < h; ++y) {
        auto *dst = reinterpret_cast<QRgb *>(img.scanLine(y0 + y)) + x0;
        for (int x = 0; x < w; ++x) {
            const int i = y * kTile + x;
            if (n == qint64(kTilePixels) * 5) { // Alpha plane, then B G R X per pixel
                const unsigned char *px = src + kTilePixels + i * 4;
                dst[x] = qRgba(px[2], px[1], px[0], src[i]);
            } else if (n == kTilePixels) { // One 8 bit channel: coverage of black
                dst[x] = qRgba(0, 0, 0, src[i]);
            } else { // 1 bit per pixel, most significant bit first
                const bool on = (src[i >> 3] >> (7 - (i & 7))) & 1;
                dst[x] = on ? qRgba(0, 0, 0, 255) : 0;
            }
        }
    }
    return true;
}

// Finds a UTF-16 "Parameter" marker in the Offscreen attribute and reads the
// bitmap size that follows it.
bool readOffscreenSize(const QByteArray &attr, int *w, int *h)
{
    const int at = attr.indexOf(utf16be("Parameter"));
    if (at < 0)
        return false;
    const int p = at + 18;
    if (attr.size() < p + 8)
        return false;
    const quint32 ww = be32(attr.constData() + p), hh = be32(attr.constData() + p + 4);
    if (ww == 0 || hh == 0 || ww > quint32(kMaxCanvasSide) || hh > quint32(kMaxCanvasSide))
        return false;
    *w = int(ww);
    *h = int(hh);
    return true;
}

// Minimal zlib inflate with a hard output cap (a hostile stream cannot expand
// beyond maxOut; qUncompress has no such bound).
struct Bits {
    const unsigned char *p;
    qint64 n;
    qint64 pos = 0;
    quint32 buf = 0;
    int cnt = 0;
    bool eof = false;
    int get(int need)
    {
        while (cnt < need) {
            if (pos >= n) {
                eof = true;
                return 0;
            }
            buf |= quint32(p[pos++]) << cnt;
            cnt += 8;
        }
        const int v = int(buf & ((1u << need) - 1));
        buf >>= need;
        cnt -= need;
        return v;
    }
};

struct Huff {
    short count[16] = {};
    short symbol[320] = {};
    bool build(const unsigned char *len, int n)
    {
        std::fill(std::begin(count), std::end(count), short(0));
        for (int i = 0; i < n; ++i)
            ++count[len[i]];
        int left = 1;
        for (int l = 1; l < 16; ++l) {
            left = (left << 1) - count[l];
            if (left < 0)
                return false;
        }
        short offs[16];
        offs[1] = 0;
        for (int l = 1; l < 15; ++l)
            offs[l + 1] = short(offs[l] + count[l]);
        for (int i = 0; i < n; ++i)
            if (len[i])
                symbol[offs[len[i]]++] = short(i);
        return true;
    }
    int decode(Bits &b) const
    {
        int code = 0, first = 0, index = 0;
        for (int l = 1; l < 16; ++l) {
            code |= b.get(1);
            if (b.eof)
                return -1;
            const int c = count[l];
            if (code - c < first)
                return symbol[index + (code - first)];
            index += c;
            first += c;
            first <<= 1;
            code <<= 1;
        }
        return -1;
    }
};

bool inflateBlock(Bits &b, QByteArray &out, qint64 maxOut, const Huff &lit, const Huff &dist)
{
    static const short lbase[] = { 3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51,
        59, 67, 83, 99, 115, 131, 163, 195, 227, 258 };
    static const short lext[] = { 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4,
        4, 5, 5, 5, 5, 0 };
    static const short dbase[] = { 1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385,
        513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577 };
    static const short dext[] = { 0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10,
        10, 11, 11, 12, 12, 13, 13 };
    for (;;) {
        int sym = lit.decode(b);
        if (sym < 0)
            return false;
        if (sym < 256) {
            if (out.size() >= maxOut)
                return false;
            out.append(char(sym));
        } else if (sym == 256) {
            return true;
        } else {
            sym -= 257;
            if (sym >= 29)
                return false;
            const int len = lbase[sym] + b.get(lext[sym]);
            const int ds = dist.decode(b);
            if (ds < 0 || ds >= 30)
                return false;
            const int d = dbase[ds] + b.get(dext[ds]);
            if (b.eof || d > out.size() || out.size() + len > maxOut)
                return false;
            for (int i = 0; i < len; ++i)
                out.append(out[out.size() - d]);
        }
    }
}

// Inflates a zlib stream; fails when the output would exceed maxOut.
bool inflateCapped(const char *z, qint64 n, qint64 maxOut, QByteArray *out)
{
    out->clear();
    if (n < 3 || (((unsigned char)z[0] & 0x0f) != 8) || ((((unsigned char)z[0] << 8) | (unsigned char)z[1]) % 31) != 0
        || ((unsigned char)z[1] & 0x20))
        return false;
    Bits b { reinterpret_cast<const unsigned char *>(z) + 2, n - 2 };
    out->reserve(int(maxOut));
    int last = 0;
    do {
        last = b.get(1);
        const int type = b.get(2);
        if (b.eof)
            return false;
        if (type == 0) {
            b.buf = 0;
            b.cnt = 0;
            if (b.pos + 4 > b.n)
                return false;
            const int len = b.p[b.pos] | (b.p[b.pos + 1] << 8);
            const int nlen = b.p[b.pos + 2] | (b.p[b.pos + 3] << 8);
            b.pos += 4;
            if (len != (~nlen & 0xffff) || b.pos + len > b.n || out->size() + len > maxOut)
                return false;
            out->append(reinterpret_cast<const char *>(b.p + b.pos), len);
            b.pos += len;
        } else if (type == 1 || type == 2) {
            Huff lit, dist;
            unsigned char lengths[320] = {};
            if (type == 1) {
                int i = 0;
                for (; i < 144; ++i) lengths[i] = 8;
                for (; i < 256; ++i) lengths[i] = 9;
                for (; i < 280; ++i) lengths[i] = 7;
                for (; i < 288; ++i) lengths[i] = 8;
                lit.build(lengths, 288);
                unsigned char dl[30];
                std::fill(std::begin(dl), std::end(dl), (unsigned char)5);
                dist.build(dl, 30);
            } else {
                const int nlen = b.get(5) + 257, ndist = b.get(5) + 1, ncode = b.get(4) + 4;
                if (b.eof || nlen > 286 || ndist > 30)
                    return false;
                static const unsigned char order[19]
                    = { 16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15 };
                unsigned char cl[19] = {};
                for (int i = 0; i < ncode; ++i)
                    cl[order[i]] = (unsigned char)b.get(3);
                Huff ch;
                if (b.eof || !ch.build(cl, 19))
                    return false;
                int idx = 0;
                while (idx < nlen + ndist) {
                    const int sym = ch.decode(b);
                    if (sym < 0)
                        return false;
                    if (sym < 16) {
                        lengths[idx++] = (unsigned char)sym;
                    } else {
                        int rep, val = 0;
                        if (sym == 16) {
                            if (idx == 0)
                                return false;
                            val = lengths[idx - 1];
                            rep = 3 + b.get(2);
                        } else if (sym == 17) {
                            rep = 3 + b.get(3);
                        } else {
                            rep = 11 + b.get(7);
                        }
                        if (b.eof || idx + rep > nlen + ndist)
                            return false;
                        while (rep--)
                            lengths[idx++] = (unsigned char)val;
                    }
                }
                if (lengths[256] == 0 || !lit.build(lengths, nlen) || !dist.build(lengths + nlen, ndist))
                    return false;
            }
            if (!inflateBlock(b, *out, maxOut, lit, dist) || b.eof)
                return false;
        } else {
            return false;
        }
    } while (!last);
    return true;
}

bool inflateTile(const char *z, qint64 n, QByteArray *out)
{
    // The largest tile is 5 bytes per pixel; anything that inflates past that
    // is hostile and fails before it can allocate.
    if (!inflateCapped(z, n, qint64(kTilePixels) * 5, out))
        return false;
    return !out->isEmpty();
}

// Reads every BlockDataBeginChunk of one external data blob into the image.
int decodeBlocks(const QByteArray &data, qint64 off, qint64 size, TileSet *set,
    const std::atomic<bool> *cancel)
{
    const QByteArray marker = utf16be("BlockDataBeginChunk");
    const char *base = data.constData() + off;
    int decoded = 0, seen = 0;
    qint64 p = 0;
    while (p + 4 + marker.size() <= size && seen < kMaxTiles) {
        if (cancel && cancel->load())
            break;
        const qint64 hit = QByteArray::fromRawData(base + p, int(size - p)).indexOf(marker);
        if (hit < 0)
            break;
        p += hit;
        // The name is preceded by its length in characters (19).
        qint64 q = p + marker.size();
        if (p < 4 || be32(base + p - 4) != 19) {
            p += 2;
            continue;
        }
        ++seen;
        if (size - q < 20) {
            break;
        }
        const quint32 index = be32(base + q);
        const quint32 hasData = be32(base + q + 16);
        q += 20;
        p = q;
        if (!hasData || size - q < 8)
            continue;
        const quint32 total = be32(base + q);
        const quint32 comp = le32(base + q + 4);
        q += 8;
        if (comp == 0 || comp > total || qint64(comp) > size - q)
            continue;
        p = q + comp;
        if (index >= quint32(set->cols) * quint32(set->rows))
            continue;
        QByteArray raw;
        if (!inflateTile(base + q, comp, &raw))
            continue;
        const qint64 n = raw.size();
        if (n != qint64(kTilePixels) * 5 && n != kTilePixels && n != kTilePixels / 8)
            continue;
        if (placeTile(set->image, int(index % quint32(set->cols)), int(index / quint32(set->cols)), raw))
            ++decoded;
    }
    return decoded;
}

// ---- SQLite ----------------------------------------------------------------

using Row = QVariantMap;
using Table = std::vector<Row>;

class Sql {
public:
    bool open(const QByteArray &bytes, QString *error)
    {
        if (!QSqlDatabase::isDriverAvailable(QStringLiteral("QSQLITE"))) {
            *error = tr("The SQLite driver is not available.");
            return false;
        }
        if (!m_file.open()) {
            *error = tr("Could not create a temporary file.");
            return false;
        }
        if (m_file.write(bytes) != bytes.size()) {
            *error = tr("Could not write the temporary database.");
            return false;
        }
        m_file.flush();
        m_name = QStringLiteral("wp_clip_") + QUuid::createUuid().toString(QUuid::Id128);
        QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), m_name);
        db.setDatabaseName(m_file.fileName());
        db.setConnectOptions(QStringLiteral("QSQLITE_OPEN_READONLY"));
        if (!db.open()) {
            *error = tr("The embedded database cannot be opened.");
            return false;
        }
        m_open = true;
        return true;
    }

    ~Sql()
    {
        if (m_name.isEmpty())
            return;
        {
            QSqlDatabase db = QSqlDatabase::database(m_name, false);
            if (db.isOpen())
                db.close();
        }
        QSqlDatabase::removeDatabase(m_name);
    }

    QStringList tables() const { return QSqlDatabase::database(m_name, false).tables(); }

    // Whole table (bounded). Missing or unreadable tables give no rows.
    Table table(const QString &name, QStringList *warnings = nullptr) const
    {
        Table out;
        if (!tables().contains(name, Qt::CaseInsensitive))
            return out;
        QSqlQuery q(QSqlDatabase::database(m_name, false));
        q.setForwardOnly(true);
        if (!q.exec(QStringLiteral("SELECT * FROM \"%1\" LIMIT %2").arg(name).arg(kMaxRows + 1)))
            return out;
        const QSqlRecord rec = q.record();
        qint64 bytes = 0;
        while (q.next()) {
            if (int(out.size()) >= kMaxRows || bytes > kMaxTableBytes) {
                if (warnings)
                    *warnings << tr("The \"%1\" table is too large; the remaining rows were ignored.")
                                     .arg(name);
                break;
            }
            Row r;
            for (int i = 0; i < rec.count(); ++i) {
                QVariant v = q.value(i);
                if (v.typeId() == QMetaType::QByteArray) {
                    QByteArray ba = v.toByteArray();
                    if (ba.size() > kMaxBlobBytes)
                        ba.truncate(kMaxBlobBytes);
                    bytes += ba.size();
                    v = ba;
                } else if (v.typeId() == QMetaType::QString) {
                    QString str = v.toString();
                    if (str.size() > kMaxBlobBytes)
                        str.truncate(kMaxBlobBytes);
                    bytes += str.size() * 2;
                    v = str;
                } else {
                    bytes += 8;
                }
                r.insert(rec.fieldName(i), v);
            }
            out.push_back(std::move(r));
        }
        return out;
    }

private:
    QTemporaryFile m_file;
    QString m_name;
    bool m_open = false;
};

qint64 intOf(const Row &r, const char *col, qint64 def = 0)
{
    const auto it = r.constFind(QString::fromLatin1(col));
    if (it == r.constEnd() || it->isNull())
        return def;
    bool ok = false;
    const qint64 v = it->toLongLong(&ok);
    return ok ? v : def;
}

double realOf(const Row &r, const char *col, double def = 0)
{
    const auto it = r.constFind(QString::fromLatin1(col));
    if (it == r.constEnd() || it->isNull())
        return def;
    bool ok = false;
    const double v = it->toDouble(&ok);
    return ok ? v : def;
}

bool hasValue(const Row &r, const char *col)
{
    const auto it = r.constFind(QString::fromLatin1(col));
    if (it == r.constEnd() || it->isNull())
        return false;
    if (it->typeId() == QMetaType::QByteArray)
        return !it->toByteArray().isEmpty();
    if (it->typeId() == QMetaType::QString)
        return !it->toString().isEmpty();
    return it->toLongLong() != 0;
}

bool anyFlag(const Row &r, std::initializer_list<const char *> cols)
{
    for (const char *c : cols)
        if (intOf(r, c) != 0)
            return true;
    return false;
}

using IdMap = std::map<qint64, const Row *>;

IdMap indexById(const Table &t)
{
    IdMap m;
    for (const Row &r : t)
        m.emplace(intOf(r, "MainId"), &r);
    return m;
}

const Row *find(const IdMap &m, qint64 id)
{
    const auto it = m.find(id);
    return it == m.end() ? nullptr : it->second;
}

struct Builder {
    const QByteArray &data;
    const std::map<QByteArray, Extra> &extras;
    const Table &layers;
    IdMap layerById, mipmaps, mipInfos, offscreens;
    int canvasW = 0, canvasH = 0;
    ClipDocument *out = nullptr;
    int count = 0;
    std::set<qint64> visited;
    const std::atomic<bool> *cancel = nullptr;
    qint64 keptPixels = 0, decodedPixels = 0;
    bool budgetWarned = false;
    struct Cached {
        QImage image;
        QPoint pos;
    };
    std::map<QByteArray, Cached> cache; // Layers sharing one external block

    Builder(const QByteArray &d, const std::map<QByteArray, Extra> &e, const Table &l)
        : data(d)
        , extras(e)
        , layers(l)
    {
    }

    void loadPixels(const Row &layer, ClipLayer *cl)
    {
        const Row *mm = find(mipmaps, intOf(layer, "LayerRenderMipmap"));
        const Row *info = mm ? find(mipInfos, intOf(*mm, "BaseMipmapInfo")) : nullptr;
        const Row *off = info ? find(offscreens, intOf(*info, "Offscreen")) : nullptr;
        if (!off) {
            return;
        }
        QByteArray id = off->value(QStringLiteral("BlockData")).toByteArray();
        // The blob holds the external id (possibly followed by padding).
        const int start = id.indexOf("extrnlid");
        if (start < 0) {
            out->warnings << tr("Layer \"%1\": no pixel data reference.").arg(cl->name);
            return;
        }
        id = id.mid(start);
        const int nul = id.indexOf('\0');
        if (nul >= 0)
            id.truncate(nul);
        const auto ex = extras.find(id);
        if (ex == extras.end()) {
            out->warnings << tr("Layer \"%1\": pixel data is missing.").arg(cl->name);
            return;
        }
        if (cancel && cancel->load())
            return;
        const auto cached = cache.find(id);
        if (cached != cache.end()) {
            cl->image = cached->second.image;
            cl->pos = cached->second.pos;
            return;
        }
        TileSet set;
        set.width = canvasW;
        set.height = canvasH;
        int w = 0, h = 0;
        if (readOffscreenSize(off->value(QStringLiteral("Attribute")).toByteArray(), &w, &h)) {
            set.width = w;
            set.height = h;
        }
        const qint64 canvasPixels = qint64(canvasW) * canvasH;
        const qint64 pixels = qint64(set.width) * set.height;
        if (pixels > kMaxCanvasPixels || pixels > std::max<qint64>(canvasPixels * 4, Q_INT64_C(1) << 22)) {
            out->warnings << tr("Layer \"%1\" is too large and was skipped.").arg(cl->name);
            return;
        }
        set.cols = (set.width + kTile - 1) / kTile;
        set.rows = (set.height + kTile - 1) / kTile;
        if (qint64(set.cols) * set.rows > kMaxTiles)
            return;
        if (decodedPixels + pixels > kMaxDecodedPixels || keptPixels + pixels > kMaxKeptPixels) {
            if (!budgetWarned)
                out->warnings << tr("The file needs too much memory; some layers were skipped.");
            budgetWarned = true;
            return;
        }
        decodedPixels += pixels;
        set.image = QImage(set.width, set.height, QImage::Format_ARGB32);
        if (set.image.isNull())
            return;
        set.image.fill(0);
        const int tiles = decodeBlocks(data, ex->second.offset, ex->second.size, &set, cancel);
        if (tiles == 0)
            return;
        QImage img = std::move(set.image);
        img.convertTo(QImage::Format_ARGB32_Premultiplied);
        // Crop to the painted pixels.
        int minX = img.width(), minY = img.height(), maxX = -1, maxY = -1;
        for (int y = 0; y < img.height(); ++y) {
            const QRgb *line = reinterpret_cast<const QRgb *>(img.constScanLine(y));
            for (int x = 0; x < img.width(); ++x) {
                if (qAlpha(line[x]) == 0)
                    continue;
                minX = std::min(minX, x);
                maxX = std::max(maxX, x);
                minY = std::min(minY, y);
                maxY = std::max(maxY, y);
            }
        }
        if (maxX < 0)
            return;
        const qint64 keep = qint64(maxX - minX + 1) * (maxY - minY + 1);
        if (keptPixels + keep > kMaxKeptPixels) {
            if (!budgetWarned)
                out->warnings << tr("The file needs too much memory; some layers were skipped.");
            budgetWarned = true;
            return;
        }
        keptPixels += keep;
        cl->image = img.copy(minX, minY, maxX - minX + 1, maxY - minY + 1);
        cl->pos = QPoint(minX, minY);
        cache[id] = { cl->image, cl->pos };
    }

    ClipLayer build(const Row &r, int depth, bool isRoot)
    {
        ClipLayer cl;
        cl.id = intOf(r, "MainId");
        cl.name = r.value(QStringLiteral("LayerName")).toString();
        cl.folder = isRoot || intOf(r, "LayerFolder") != 0;
        cl.visible = (intOf(r, "LayerVisibility", 1) & 1) != 0;
        cl.opacity = int(std::clamp<qint64>(intOf(r, "LayerOpacity", 256), 0, 256));
        cl.composite = int(intOf(r, "LayerComposite"));
        cl.clipToBelow = intOf(r, "LayerClip") != 0;
        cl.locked = intOf(r, "LayerLock") != 0;
        cl.draft = anyFlag(r, { "LayerDraft", "DraftLayer", "LayerUseDraft" });
        cl.reference = anyFlag(r, { "ReferenceLayer", "LayerReference", "LayerUseReference" });
        if (cl.name.isEmpty())
            cl.name = cl.folder ? tr("Folder") : tr("Layer");
        if (cl.folder) {
            if (depth >= kMaxDepth) {
                out->warnings << tr("Folder \"%1\" is nested too deeply and was cut off.").arg(cl.name);
                return cl;
            }
            qint64 child = intOf(r, "LayerFirstChildIndex");
            while (child != 0 && count < kMaxLayers) {
                const Row *cr = find(layerById, child);
                if (!cr || !visited.insert(child).second)
                    break; // Dangling or cyclic link
                ++count;
                cl.children.push_back(build(*cr, depth + 1, false));
                child = intOf(*cr, "LayerNextIndex");
            }
            return cl;
        }
        if (hasValue(r, "TextLayerType") || hasValue(r, "TextLayerString")
            || hasValue(r, "TextLayerAttributes")) {
            cl.placeholder = true;
            cl.note = tr("text layer");
        } else if (hasValue(r, "VectorNormalType") || hasValue(r, "VectorNormalStrokeIndex")
            || hasValue(r, "VectorNormalFillIndex")) {
            cl.placeholder = true;
            cl.note = tr("vector layer");
        } else if (hasValue(r, "FilterLayerInfo")) {
            cl.placeholder = true;
            cl.note = tr("filter layer");
        } else if (hasValue(r, "Layer3DInfo") || hasValue(r, "LayerObjectInfo")) {
            cl.placeholder = true;
            cl.note = tr("3D layer");
        } else if (intOf(r, "LayerRenderMipmap") == 0) {
            cl.placeholder = true;
            cl.note = tr("layer without raster data");
        }
        if (cl.placeholder)
            out->warnings << tr("Layer \"%1\" is a %2; imported as an empty placeholder.")
                                 .arg(cl.name, cl.note);
        else
            loadPixels(r, &cl);
        return cl;
    }
};

} // namespace

int blendModeFromClip(int composite, bool *exact)
{
    using BM = wp::BlendMode;
    BM m = BM::Normal;
    bool ok = true;
    switch (composite) {
    case 0: break;
    case 1: m = BM::Darken; break;
    case 2: m = BM::Multiply; break;
    case 3: m = BM::ColorBurn; break;
    case 4: m = BM::LinearBurn; break;
    case 5: m = BM::Subtract; break;
    case 7: m = BM::Lighten; break;
    case 8: m = BM::Screen; break;
    case 9: m = BM::ColorDodge; break;
    case 10: m = BM::GlowDodge; break;
    case 11: m = BM::Add; break;
    case 12: m = BM::AddGlow; break;
    case 14: m = BM::Overlay; break;
    case 15: m = BM::SoftLight; break;
    case 16: m = BM::HardLight; break;
    case 17: m = BM::VividLight; break;
    case 18: m = BM::LinearLight; break;
    case 19: m = BM::PinLight; break;
    case 20: m = BM::Difference; break;
    case 21: m = BM::Exclusion; break;
    case 22: m = BM::Hue; break;
    case 23: m = BM::Saturation; break;
    case 24: m = BM::Color; break;
    case 25: m = BM::Brightness; break;
    default: ok = false; break;
    }
    if (exact)
        *exact = ok;
    return int(m);
}

bool parseClipContainer(const QByteArray &data, std::vector<ClipChunkInfo> *chunks, QString *error)
{
    auto fail = [&](const QString &m) {
        if (error)
            *error = m;
        return false;
    };
    chunks->clear();
    if (data.size() < 24 || !data.startsWith("CSFCHUNK"))
        return fail(tr("This is not a Clip Studio file."));
    if (data.size() > kMaxFileSize)
        return fail(tr("The file is too large."));
    // The header stores where the first chunk starts; fall back to the fixed
    // 24 byte header when that offset does not lead to a valid chunk.
    quint64 first = be64(data.constData() + 16);
    if (first < 24 || first > quint64(data.size()))
        first = 24;
    auto scan = [&](qint64 start, QString *why) {
        chunks->clear();
        qint64 p = start;
        while (p < data.size()) {
            if (data.size() - p < 16) {
                if (chunks->empty())
                    *why = tr("The file is truncated.");
                return !chunks->empty(); // Trailing padding is tolerated
            }
            if (int(chunks->size()) >= kMaxChunks) {
                *why = tr("The file has too many chunks.");
                return false;
            }
            ClipChunkInfo c;
            c.tag = data.mid(int(p), 8);
            if (!c.tag.startsWith("CHNK")) {
                if (chunks->empty())
                    *why = tr("The chunk structure is damaged.");
                return !chunks->empty(); // Data after the last chunk is ignored
            }
            const quint64 size = be64(data.constData() + p + 8);
            p += 16;
            if (size > quint64(data.size() - p)) {
                *why = tr("The file is truncated.");
                return false;
            }
            c.offset = p;
            c.size = qint64(size);
            p += c.size;
            chunks->push_back(c);
            if (c.tag == "CHNKFoot")
                break;
        }
        return true;
    };
    QString why;
    if (scan(qint64(first), &why))
        return true;
    if (first != 24 && scan(24, &why))
        return true;
    return fail(why.isEmpty() ? tr("The chunk structure is damaged.") : why);
}

bool readClipData(const QByteArray &data, ClipDocument *out, QString *error, const std::atomic<bool> *cancel)
{
    auto fail = [&](const QString &m) {
        if (error)
            *error = m;
        return false;
    };
    *out = ClipDocument();
    std::vector<ClipChunkInfo> chunks;
    if (!parseClipContainer(data, &chunks, error))
        return false;
    std::map<QByteArray, Extra> extras;
    const ClipChunkInfo *sqlChunk = nullptr;
    for (const ClipChunkInfo &c : chunks) {
        if (c.tag == "CHNKSQLi" && !sqlChunk) {
            sqlChunk = &c;
        } else if (c.tag == "CHNKExta") {
            QByteArray id;
            Extra ex;
            if (parseExta(data, c, &id, &ex))
                extras.emplace(id, ex);
            else
                out->warnings << tr("A damaged external data chunk was ignored.");
        }
    }
    if (!sqlChunk || sqlChunk->size < 100)
        return fail(tr("The file has no layer database."));
    QString err;
    Sql sql;
    if (!sql.open(data.mid(int(sqlChunk->offset), int(sqlChunk->size)), &err))
        return fail(err);

    const Table canvases = sql.table(QStringLiteral("Canvas"));
    if (canvases.empty())
        return fail(tr("The file has no canvas information."));
    const Row &canvas = canvases.front();
    const qint64 w = intOf(canvas, "CanvasWidth"), h = intOf(canvas, "CanvasHeight");
    if (w <= 0 || h <= 0 || w > kMaxCanvasSide || h > kMaxCanvasSide || w * h > kMaxCanvasPixels)
        return fail(tr("The canvas size is invalid."));
    out->width = int(w);
    out->height = int(h);
    out->dpi = realOf(canvas, "CanvasResolution", 72.0);
    if (!(out->dpi > 0.0 && out->dpi < 100000.0))
        out->dpi = 72.0;

    const Table layers = sql.table(QStringLiteral("Layer"), &out->warnings);
    if (layers.empty())
        return fail(tr("The file has no layers."));
    const qint64 canvasId = intOf(canvas, "MainId");
    const Table mipmaps = sql.table(QStringLiteral("Mipmap"), &out->warnings);
    const Table mipInfos = sql.table(QStringLiteral("MipmapInfo"), &out->warnings);
    const Table offscreens = sql.table(QStringLiteral("Offscreen"), &out->warnings);

    Builder b(data, extras, layers);
    b.out = out;
    b.cancel = cancel;
    b.canvasW = out->width;
    b.canvasH = out->height;
    for (const Row &r : layers) {
        if (!r.contains(QStringLiteral("CanvasId")) || intOf(r, "CanvasId") == canvasId
            || canvases.size() == 1)
            b.layerById.emplace(intOf(r, "MainId"), &r);
    }
    b.mipmaps = indexById(mipmaps);
    b.mipInfos = indexById(mipInfos);
    b.offscreens = indexById(offscreens);

    const Row *root = find(b.layerById, intOf(canvas, "CanvasRootFolder"));
    if (!root)
        return fail(tr("The layer tree has no root."));
    b.visited.insert(intOf(*root, "MainId"));
    out->root = b.build(*root, 0, true);
    if (cancel && cancel->load())
        return fail(tr("The import was cancelled."));

    // Animation timeline (frame range and rate), where present.
    const Table timelines = sql.table(QStringLiteral("TimeLine"));
    for (const Row &t : timelines) {
        const qint64 s = intOf(t, "StartFrame"), e = intOf(t, "EndFrame");
        if (e > s && e - s <= 100000) {
            out->frameCount = int(e - s);
            const double fps = realOf(t, "FrameRate", realOf(canvas, "CanvasDefaultFrameRate", 0));
            if (fps >= 1.0 && fps <= 240.0)
                out->fps = fps;
            break;
        }
    }
    return true;
}

bool readClipFile(const QString &path, ClipDocument *out, QString *error, const std::atomic<bool> *cancel)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        if (error)
            *error = tr("The file cannot be opened.");
        return false;
    }
    if (f.size() > kMaxFileSize) {
        if (error)
            *error = tr("The file is too large.");
        return false;
    }
    return readClipData(f.readAll(), out, error, cancel);
}

} // namespace wp::io::clip
