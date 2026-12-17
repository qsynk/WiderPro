#include "io/psd/PsdFile.h"

#include <QCoreApplication>
#include <QFile>
#include <QSaveFile>

#include <algorithm>
#include <cstring>
#include <map>

namespace wp::io::psd {

namespace {

QString tr(const char *s)
{
    return QCoreApplication::translate("wp::io::Psd", s);
}

// ---- Reading --------------------------------------------------------------

struct Cursor {
    const uchar *d = nullptr;
    qint64 size = 0;
    qint64 p = 0;
    bool ok = true;

    bool need(qint64 n)
    {
        if (n < 0 || p > size || n > size - p) {
            ok = false;
            return false;
        }
        return true;
    }
    quint32 u8()
    {
        if (!need(1))
            return 0;
        return d[p++];
    }
    quint32 u16()
    {
        if (!need(2))
            return 0;
        const quint32 v = (quint32(d[p]) << 8) | d[p + 1];
        p += 2;
        return v;
    }
    quint32 u32()
    {
        if (!need(4))
            return 0;
        const quint32 v = (quint32(d[p]) << 24) | (quint32(d[p + 1]) << 16)
            | (quint32(d[p + 2]) << 8) | d[p + 3];
        p += 4;
        return v;
    }
    quint64 u64()
    {
        const quint64 hi = u32();
        const quint64 lo = u32();
        return (hi << 32) | lo;
    }
    quint64 lenField(bool large) { return large ? u64() : u32(); }
    void skip(qint64 n)
    {
        if (need(n))
            p += n;
    }
    QByteArray bytes(qint64 n)
    {
        if (!need(n) || n > 0x7fffffff)
            return {};
        QByteArray b(reinterpret_cast<const char *>(d + p), int(n));
        p += n;
        return b;
    }
    Cursor sub(qint64 length) const
    {
        Cursor c;
        c.d = d;
        c.p = p;
        c.size = size;
        if (length >= 0 && length < size - p)
            c.size = p + length;
        c.ok = ok;
        return c;
    }
};

// Limits that keep hostile files from forcing huge allocations or deep recursion.
constexpr qint64 kMaxPlaneBytes = qint64(1) << 30; // one decoded channel plane
constexpr qint64 kMaxImageBytes = qint64(1) << 30; // one RGBA64 layer image
constexpr qint64 kMaxTotalImageBytes = qint64(3) << 30; // all layers together
constexpr int kMaxGroupDepth = 128;

bool bigLengthKey(const QByteArray &key)
{
    static const char *keys[] = { "LMsk", "Lr16", "Lr32", "Layr", "Mt16", "Mt32", "Mtrn", "Alph",
        "FMsk", "lnk2", "FEid", "FXid", "PxSD", "lnkD", "lnk3" };
    for (const char *k : keys)
        if (key == k)
            return true;
    return false;
}

QString fromPascal(const QByteArray &b)
{
    return QString::fromLatin1(b);
}

struct ChannelInfo {
    int id = 0;
    qint64 length = 0;
};

struct Record {
    PsdLayer layer;
    QRect rect;
    QVector<ChannelInfo> channels;
};

void predictorDecode(uchar *row, int w, int depth)
{
    if (depth == 8) {
        for (int x = 1; x < w; ++x)
            row[x] = uchar(row[x] + row[x - 1]);
    } else {
        for (int x = 1; x < w; ++x) {
            const unsigned prev = (unsigned(row[(x - 1) * 2]) << 8) | row[(x - 1) * 2 + 1];
            const unsigned cur = (unsigned(row[x * 2]) << 8) | row[x * 2 + 1];
            const unsigned v = (prev + cur) & 0xffff;
            row[x * 2] = uchar(v >> 8);
            row[x * 2 + 1] = uchar(v & 0xff);
        }
    }
}

// Decodes `planes` channel planes of w x h samples. For RLE the row-length
// table of all planes comes first (it is a single plane for layer channels).
bool decodePlanes(Cursor &c, int comp, int planes, int w, int h, int depth, bool large,
    QVector<QByteArray> *out)
{
    const int bpc = depth / 8;
    const qint64 rowBytes = qint64(w) * bpc;
    out->clear();
    if (w <= 0 || h <= 0 || planes <= 0 || rowBytes * h > kMaxPlaneBytes)
        return false;
    if (comp == 0) {
        for (int i = 0; i < planes; ++i) {
            QByteArray b = c.bytes(rowBytes * h);
            if (!c.ok)
                return false;
            out->push_back(b);
        }
        return true;
    }
    if (comp == 1) {
        // The count table must fit in the data, and RLE expands at most 64:1.
        const qint64 tableBytes = qint64(planes) * h * (large ? 4 : 2);
        if (tableBytes > c.size - c.p || rowBytes * h > (c.size - c.p) * 64)
            return false;
        QVector<quint32> counts(planes * h);
        for (quint32 &n : counts)
            n = large ? quint32(c.u32()) : c.u16();
        if (!c.ok)
            return false;
        for (int i = 0; i < planes; ++i) {
            QByteArray plane(int(rowBytes * h), '\0');
            for (int y = 0; y < h; ++y) {
                const quint32 n = counts[i * h + y];
                if (!c.need(n))
                    return false;
                if (!unpackBits(c.d + c.p, int(n), reinterpret_cast<uchar *>(plane.data()) + y * rowBytes,
                        int(rowBytes)))
                    return false;
                c.p += n;
            }
            out->push_back(plane);
        }
        return true;
    }
    if ((comp == 2 || comp == 3) && planes == 1) {
        const qint64 expect = rowBytes * h;
        const qint64 avail = c.size - c.p;
        if (avail > 0x7fffff00 || expect > avail * 1100 + 1024) // zlib expands at most ~1032:1
            return false;
        QByteArray z;
        z.reserve(int(avail) + 4);
        z.append(char((expect >> 24) & 0xff));
        z.append(char((expect >> 16) & 0xff));
        z.append(char((expect >> 8) & 0xff));
        z.append(char(expect & 0xff));
        z.append(reinterpret_cast<const char *>(c.d + c.p), int(avail));
        QByteArray raw = qUncompress(z);
        if (raw.size() < expect)
            return false;
        raw.resize(int(expect));
        if (comp == 3)
            for (int y = 0; y < h; ++y)
                predictorDecode(reinterpret_cast<uchar *>(raw.data()) + y * rowBytes, w, depth);
        out->push_back(raw);
        c.p = c.size;
        return true;
    }
    return false;
}

inline quint16 sampleAt(const QByteArray &plane, qint64 index, int depth)
{
    const uchar *d = reinterpret_cast<const uchar *>(plane.constData());
    if (depth == 8)
        return quint16(d[index] * 257);
    return quint16((unsigned(d[index * 2]) << 8) | d[index * 2 + 1]);
}

// planes by channel id: 0..2 colour (or 0 grey), -1 alpha.
QImage assembleImage(
    int w, int h, int depth, bool grey, const std::map<int, QByteArray> &planes, bool defaultOpaque)
{
    if (w <= 0 || h <= 0)
        return {};
    QImage img(w, h, QImage::Format_RGBA64);
    if (img.isNull())
        return {};
    auto find = [&](int id) -> const QByteArray * {
        auto it = planes.find(id);
        return it == planes.end() ? nullptr : &it->second;
    };
    const QByteArray *r = find(0);
    const QByteArray *g = grey ? r : find(1);
    const QByteArray *b = grey ? r : find(2);
    const QByteArray *a = find(-1);
    for (int y = 0; y < h; ++y) {
        quint16 *line = reinterpret_cast<quint16 *>(img.scanLine(y));
        for (int x = 0; x < w; ++x) {
            const qint64 i = qint64(y) * w + x;
            line[x * 4 + 0] = r ? sampleAt(*r, i, depth) : 0;
            line[x * 4 + 1] = g ? sampleAt(*g, i, depth) : 0;
            line[x * 4 + 2] = b ? sampleAt(*b, i, depth) : 0;
            line[x * 4 + 3] = a ? sampleAt(*a, i, depth) : (defaultOpaque ? 0xffff : 0);
        }
    }
    return img;
}

LayerKind kindFromDivider(quint32 type)
{
    switch (type) {
    case 1:
        return LayerKind::GroupOpen;
    case 2:
        return LayerKind::GroupClosed;
    case 3:
        return LayerKind::GroupEnd;
    default:
        return LayerKind::Normal;
    }
}

bool parseLayerInfo(Cursor c, bool large, int depth, bool grey, PsdDocument *doc, QString *error)
{
    int count = int(qint16(c.u16()));
    if (!c.ok)
        return false;
    count = std::abs(count);
    QVector<Record> records;
    records.reserve(count);
    qint64 totalImageBytes = 0;
    int groupDepth = 0;
    for (int i = 0; i < count; ++i) {
        Record rec;
        const qint32 top = qint32(c.u32());
        const qint32 left = qint32(c.u32());
        const qint32 bottom = qint32(c.u32());
        const qint32 right = qint32(c.u32());
        // Inverted rects are empty (width/height clamp to 0), never negative: a product of two
        // negatives would otherwise be a huge positive and overflow.
        const qint64 rw = std::max<qint64>(0, qint64(right) - left);
        const qint64 rh = std::max<qint64>(0, qint64(bottom) - top);
        if (rw > 300000 || rh > 300000 || rw * rh * 8 > kMaxImageBytes) {
            if (error)
                *error = tr("A layer is too large.");
            return false;
        }
        rec.rect = QRect(left, top, int(rw), int(rh));
        totalImageBytes += rw * rh * 8;
        if (totalImageBytes > kMaxTotalImageBytes) {
            if (error)
                *error = tr("The layers need too much memory.");
            return false;
        }
        const int nch = int(c.u16());
        if (!c.ok || nch > 64) {
            if (error)
                *error = tr("The layer records are damaged.");
            return false;
        }
        for (int k = 0; k < nch; ++k) {
            ChannelInfo ci;
            ci.id = int(qint16(c.u16()));
            ci.length = qint64(c.lenField(large));
            rec.channels.push_back(ci);
        }
        const QByteArray sig = c.bytes(4);
        if (!c.ok || sig != "8BIM") {
            if (error)
                *error = tr("The layer records are damaged.");
            return false;
        }
        rec.layer.blendKey = c.bytes(4);
        rec.layer.opacity = int(c.u8());
        rec.layer.clipping = c.u8() != 0;
        const quint32 flags = c.u8();
        rec.layer.visible = (flags & 2) == 0;
        c.skip(1);
        const quint32 extraLen = c.u32();
        Cursor extra = c.sub(extraLen);
        if (!c.ok || c.p + extraLen > c.size) {
            if (error)
                *error = tr("The layer records are damaged.");
            return false;
        }
        const qint64 extraEnd = c.p + extraLen;
        // Layer mask data, blending ranges
        extra.skip(extra.u32());
        extra.skip(extra.u32());
        // Pascal name, padded to a multiple of 4
        const quint32 nameLen = extra.u8();
        const QByteArray nameBytes = extra.bytes(nameLen);
        extra.skip((4 - ((1 + nameLen) % 4)) % 4);
        rec.layer.name = fromPascal(nameBytes);
        while (extra.ok && extra.p + 12 <= extra.size) {
            const QByteArray bsig = extra.bytes(4);
            if (bsig != "8BIM" && bsig != "8B64")
                break;
            const QByteArray key = extra.bytes(4);
            const quint64 len = extra.lenField(large && bigLengthKey(key));
            if (!extra.ok || len > quint64(extra.size - extra.p))
                break;
            Cursor blk = extra.sub(qint64(len));
            if (key == "luni") {
                const quint32 n = blk.u32();
                QString s;
                for (quint32 k = 0; k < n && blk.ok && blk.p + 2 <= blk.size; ++k)
                    s.append(QChar(ushort(blk.u16())));
                if (blk.ok && !s.isEmpty())
                    rec.layer.name = s;
            } else if (key == "lsct" || key == "lsdk") {
                rec.layer.kind = kindFromDivider(blk.u32());
                // Folder blend modes can be stored in the section divider,
                // even when the ordinary layer record says Normal.
                if (len >= 12 && blk.bytes(4) == "8BIM")
                    rec.layer.blendKey = blk.bytes(4);
            }
            extra.skip(qint64(len));
        }
        c.p = extraEnd;
        if (rec.layer.kind == LayerKind::GroupEnd) {
            if (++groupDepth > kMaxGroupDepth) {
                if (error)
                    *error = tr("The layer groups are nested too deeply.");
                return false;
            }
        } else if (rec.layer.kind == LayerKind::GroupOpen
            || rec.layer.kind == LayerKind::GroupClosed) {
            groupDepth = std::max(0, groupDepth - 1);
        }
        records.push_back(rec);
    }
    // Channel image data follows the records, in the same order.
    for (Record &rec : records) {
        std::map<int, QByteArray> planes;
        for (const ChannelInfo &ci : rec.channels) {
            if (!c.need(ci.length)) {
                if (error)
                    *error = tr("The layer pixel data is truncated.");
                return false;
            }
            Cursor cc = c.sub(ci.length);
            c.p += ci.length;
            if (ci.length < 2 || ci.id < -1 || rec.rect.isEmpty())
                continue; // Masks and empty layers carry nothing we use
            const int comp = int(cc.u16());
            QVector<QByteArray> out;
            if (!decodePlanes(cc, comp, 1, rec.rect.width(), rec.rect.height(), depth, large, &out)) {
                if (error)
                    *error = tr("Unsupported or damaged channel compression (%1).").arg(comp);
                return false;
            }
            planes[ci.id] = out.value(0);
        }
        if (!rec.rect.isEmpty())
            rec.layer.image
                = assembleImage(rec.rect.width(), rec.rect.height(), depth, grey, planes, true);
        rec.layer.pos = rec.rect.topLeft();
        doc->layers.push_back(rec.layer);
    }
    return true;
}

// ---- Writing ----------------------------------------------------------------

class Writer {
public:
    void u8(unsigned v) { m_b.append(char(v & 0xff)); }
    void u16(unsigned v)
    {
        u8(v >> 8);
        u8(v);
    }
    void u32(quint32 v)
    {
        u16(v >> 16);
        u16(v & 0xffff);
    }
    void u64(quint64 v)
    {
        u32(quint32(v >> 32));
        u32(quint32(v & 0xffffffffu));
    }
    void len(quint64 v, bool large)
    {
        if (large)
            u64(v);
        else
            u32(quint32(v));
    }
    void raw(const QByteArray &b) { m_b.append(b); }
    void raw(const char *s, int n) { m_b.append(s, n); }
    void pad(int multiple)
    {
        while (m_b.size() % multiple)
            m_b.append('\0');
    }
    qint64 size() const { return m_b.size(); }
    const QByteArray &data() const { return m_b; }

private:
    QByteArray m_b;
};

inline int toByteSample(quint16 v)
{
    return (int(v) + 128) / 257;
}

// RLE-compressed channel (compression marker included) for channel `ch` (0..3 = R,G,B,A).
QByteArray encodeChannel(const QImage &img, int ch, int depth, bool large)
{
    const int w = img.width(), h = img.height();
    const int bpc = depth / 8;
    QVector<QByteArray> rows;
    rows.reserve(h);
    QByteArray rowBuf(w * bpc, '\0');
    for (int y = 0; y < h; ++y) {
        const quint16 *line = reinterpret_cast<const quint16 *>(img.constScanLine(y));
        uchar *dst = reinterpret_cast<uchar *>(rowBuf.data());
        for (int x = 0; x < w; ++x) {
            const quint16 v = line[x * 4 + ch];
            if (depth == 8) {
                dst[x] = uchar(toByteSample(v));
            } else {
                dst[x * 2] = uchar(v >> 8);
                dst[x * 2 + 1] = uchar(v & 0xff);
            }
        }
        rows.push_back(packBits(dst, w * bpc));
    }
    Writer fixed;
    fixed.u16(1);
    for (const QByteArray &r : rows) {
        if (large)
            fixed.u32(quint32(r.size()));
        else
            fixed.u16(unsigned(r.size()));
    }
    for (const QByteArray &r : rows)
        fixed.raw(r);
    return fixed.data();
}

QByteArray pascalName(const QString &name)
{
    QByteArray b = name.toLatin1();
    for (int i = 0; i < name.size() && i < b.size(); ++i)
        if (name[i].unicode() > 255)
            b[i] = '?';
    b = b.left(255);
    QByteArray out;
    out.append(char(b.size()));
    out.append(b);
    while (out.size() % 4)
        out.append('\0');
    return out;
}

void writeBlock(Writer &w, const char *key, const QByteArray &payload, bool large, bool bigKey)
{
    QByteArray p = payload;
    while (p.size() % 4)
        p.append('\0');
    w.raw("8BIM", 4);
    w.raw(key, 4);
    w.len(quint64(p.size()), large && bigKey);
    w.raw(p);
}

QByteArray layerInfoBlock(const PsdDocument &doc, QString *error)
{
    const bool large = doc.large;
    const int depth = doc.depth;
    struct Prepared {
        QByteArray channels[4];
        QRect rect;
    };
    QVector<Prepared> prep(doc.layers.size());
    Writer rec;
    rec.u16(unsigned(doc.layers.size()));
    for (int i = 0; i < doc.layers.size(); ++i) {
        const PsdLayer &l = doc.layers[i];
        Prepared &pr = prep[i];
        QImage img = l.image;
        if (!img.isNull() && img.format() != QImage::Format_RGBA64)
            img = img.convertToFormat(QImage::Format_RGBA64);
        const bool hasPixels = !img.isNull() && img.width() > 0 && img.height() > 0;
        pr.rect = hasPixels ? QRect(l.pos, img.size()) : QRect(0, 0, 0, 0);
        for (int ch = 0; ch < 4; ++ch) {
            if (hasPixels) {
                pr.channels[ch] = encodeChannel(img, ch, depth, large);
            } else {
                pr.channels[ch] = QByteArray(2, '\0'); // raw, no data
            }
        }
        rec.u32(quint32(pr.rect.top()));
        rec.u32(quint32(pr.rect.left()));
        rec.u32(quint32(hasPixels ? pr.rect.bottom() + 1 : 0));
        rec.u32(quint32(hasPixels ? pr.rect.right() + 1 : 0));
        rec.u16(4);
        static const int ids[4] = { 0, 1, 2, -1 };
        for (int ch = 0; ch < 4; ++ch) {
            rec.u16(unsigned(ids[ch]) & 0xffff);
            rec.len(quint64(pr.channels[ch].size()), large);
        }
        rec.raw("8BIM", 4);
        const bool group = l.kind == LayerKind::GroupOpen || l.kind == LayerKind::GroupClosed
            || l.kind == LayerKind::GroupEnd;
        QByteArray key = l.blendKey.size() == 4 ? l.blendKey : QByteArray("norm");
        if (l.kind == LayerKind::GroupEnd && key == "norm")
            key = "pass";
        rec.raw(key);
        rec.u8(unsigned(std::clamp(l.opacity, 0, 255)));
        rec.u8(l.clipping ? 1 : 0);
        rec.u8((l.visible ? 0 : 2) | 8); // bit 3: pixel data irrelevant flag is valid
        rec.u8(0);

        Writer extra;
        extra.u32(0); // Layer mask
        extra.u32(0); // Blending ranges
        extra.raw(pascalName(l.name));
        // Unicode name
        {
            Writer u;
            u.u32(quint32(l.name.size()));
            for (QChar ch : l.name)
                u.u16(ch.unicode());
            u.u16(0);
            writeBlock(extra, "luni", u.data(), large, false);
        }
        if (group) {
            Writer s;
            const quint32 type = l.kind == LayerKind::GroupOpen
                ? 1
                : (l.kind == LayerKind::GroupClosed ? 2 : 3);
            s.u32(type);
            s.raw("8BIM", 4);
            s.raw(key);
            writeBlock(extra, "lsct", s.data(), large, false);
        }
        rec.u32(quint32(extra.size()));
        rec.raw(extra.data());
    }
    for (const Prepared &pr : prep)
        for (int ch = 0; ch < 4; ++ch)
            rec.raw(pr.channels[ch]);
    rec.pad(4);
    if (error)
        error->clear();
    return rec.data();
}

} // namespace

QByteArray packBits(const uchar *src, int n)
{
    QByteArray out;
    out.reserve(n + n / 64 + 2);
    int i = 0;
    while (i < n) {
        int run = 1;
        while (i + run < n && src[i + run] == src[i] && run < 128)
            ++run;
        if (run >= 3 || (run == 2 && i + 2 >= n)) {
            out.append(char(1 - run));
            out.append(char(src[i]));
            i += run;
            continue;
        }
        int j = i;
        while (j < n && j - i < 128) {
            if (j + 2 < n && src[j] == src[j + 1] && src[j] == src[j + 2])
                break;
            ++j;
        }
        if (j == i)
            j = i + 1;
        out.append(char(j - i - 1));
        out.append(reinterpret_cast<const char *>(src + i), j - i);
        i = j;
    }
    return out;
}

bool unpackBits(const uchar *src, int srcLen, uchar *dst, int dstLen)
{
    int s = 0, d = 0;
    while (d < dstLen && s < srcLen) {
        const int n = int(qint8(src[s++]));
        if (n >= 0) {
            const int cnt = n + 1;
            if (s + cnt > srcLen)
                return false;
            const int c = std::min(cnt, dstLen - d);
            std::memcpy(dst + d, src + s, size_t(c));
            d += c;
            s += cnt;
        } else if (n != -128) {
            const int cnt = 1 - n;
            if (s >= srcLen)
                return false;
            const int c = std::min(cnt, dstLen - d);
            std::memset(dst + d, src[s], size_t(c));
            d += c;
            ++s;
        }
    }
    return d >= dstLen;
}

bool isPsdFile(const QByteArray &head)
{
    return head.size() >= 6 && head.startsWith("8BPS");
}

bool readPsd(const QByteArray &data, PsdDocument *out, QString *error)
{
    auto fail = [&](const QString &m) {
        if (error)
            *error = m;
        return false;
    };
    Cursor c;
    c.d = reinterpret_cast<const uchar *>(data.constData());
    c.size = data.size();
    if (c.size < 26 || !data.startsWith("8BPS"))
        return fail(tr("This is not a Photoshop file."));
    c.skip(4);
    const int version = int(c.u16());
    if (version != 1 && version != 2)
        return fail(tr("Unknown Photoshop file version %1.").arg(version));
    const bool large = version == 2;
    c.skip(6);
    const int channels = int(c.u16());
    const int height = int(c.u32());
    const int width = int(c.u32());
    const int depth = int(c.u16());
    const int mode = int(c.u16());
    const int maxDim = large ? 300000 : 30000;
    if (width <= 0 || height <= 0 || width > maxDim || height > maxDim)
        return fail(tr("The document size is invalid."));
    if (depth != 8 && depth != 16)
        return fail(tr("Only 8 and 16 bit documents are supported (this one is %1 bit).").arg(depth));
    if (mode != 1 && mode != 3)
        return fail(tr("Only RGB and Grayscale documents are supported."));
    const bool grey = mode == 1;

    PsdDocument doc;
    doc.width = width;
    doc.height = height;
    doc.depth = depth;
    doc.large = large;

    c.skip(c.u32()); // Colour mode data
    c.skip(c.u32()); // Image resources
    if (!c.ok)
        return fail(tr("The file is truncated."));

    const quint64 lmLen = c.lenField(large);
    if (!c.ok || lmLen > quint64(c.size - c.p))
        return fail(tr("The file is truncated."));
    const qint64 lmEnd = c.p + qint64(lmLen);
    if (lmLen > 0) {
        Cursor lc = c.sub(qint64(lmLen));
        const quint64 liLen = lc.lenField(large);
        if (!lc.ok || liLen > quint64(lc.size - lc.p))
            return fail(tr("The file is truncated."));
        if (liLen > 0) {
            Cursor li = lc.sub(qint64(liLen));
            QString err;
            if (!parseLayerInfo(li, large, depth, grey, &doc, &err))
                return fail(err.isEmpty() ? tr("The layer data is damaged.") : err);
        }
        lc.skip(qint64(liLen));
        if (lc.ok && lc.p + 4 <= lc.size) {
            const quint32 gl = lc.u32();
            lc.skip(gl);
        }
        // Additional layer information: 16/32-bit documents keep their layers here.
        while (lc.ok && lc.p + 12 <= lc.size) {
            const QByteArray sig = lc.bytes(4);
            if (sig != "8BIM" && sig != "8B64")
                break;
            const QByteArray key = lc.bytes(4);
            const quint64 len = lc.lenField(large && bigLengthKey(key));
            if (!lc.ok || len > quint64(lc.size - lc.p))
                break;
            if ((key == "Lr16" || key == "Lr32" || key == "Layr") && doc.layers.isEmpty()) {
                QString err;
                if (!parseLayerInfo(lc.sub(qint64(len)), large, depth, grey, &doc, &err))
                    return fail(err.isEmpty() ? tr("The layer data is damaged.") : err);
            }
            lc.skip(qint64(len));
            // Blocks may or may not include their trailing padding.
            if (lc.p + 4 <= lc.size && std::memcmp(lc.d + lc.p, "8BIM", 4) != 0
                && std::memcmp(lc.d + lc.p, "8B64", 4) != 0) {
                for (int pad = 1; pad <= 3 && lc.p + pad + 4 <= lc.size; ++pad)
                    if (std::memcmp(lc.d + lc.p + pad, "8BIM", 4) == 0
                        || std::memcmp(lc.d + lc.p + pad, "8B64", 4) == 0) {
                        lc.p += pad;
                        break;
                    }
            }
        }
    }
    c.p = lmEnd;

    // Merged image (optional for us: ignore failures)
    if (c.p + 2 <= c.size && channels >= (grey ? 1 : 3)) {
        const int comp = int(c.u16());
        QVector<QByteArray> planes;
        const int n = std::min(channels, grey ? 2 : 4);
        // Planes beyond those we use still occupy the data, but we stop after the ones we read
        // (they come first). For RLE the count table covers every channel.
        if (comp == 0 || comp == 1) {
            QVector<QByteArray> all;
            Cursor mc = c;
            bool ok = false;
            if (comp == 0) {
                ok = decodePlanes(mc, 0, n, width, height, depth, large, &all);
            } else {
                // Row count table for all channels, then the planes in order.
                const qint64 rowBytes = qint64(width) * (depth / 8);
                const qint64 tableBytes = qint64(channels) * height * (large ? 4 : 2);
                QVector<quint32> counts;
                if (tableBytes <= mc.size - mc.p && rowBytes * height <= kMaxPlaneBytes
                    && rowBytes * height <= (mc.size - mc.p) * 64) {
                    counts.resize(channels * height);
                    for (quint32 &cn : counts)
                        cn = large ? quint32(mc.u32()) : mc.u16();
                    ok = mc.ok;
                }
                for (int i = 0; ok && i < n; ++i) {
                    QByteArray plane(int(rowBytes * height), '\0');
                    for (int y = 0; y < height && ok; ++y) {
                        const quint32 cn = counts[i * height + y];
                        if (!mc.need(cn)) {
                            ok = false;
                            break;
                        }
                        unpackBits(mc.d + mc.p, int(cn),
                            reinterpret_cast<uchar *>(plane.data()) + y * rowBytes, int(rowBytes));
                        mc.p += cn;
                    }
                    all.push_back(plane);
                }
            }
            if (ok) {
                std::map<int, QByteArray> map;
                if (grey) {
                    map[0] = all.value(0);
                    if (all.size() > 1)
                        map[-1] = all.value(1);
                } else {
                    map[0] = all.value(0);
                    map[1] = all.value(1);
                    map[2] = all.value(2);
                    if (all.size() > 3)
                        map[-1] = all.value(3);
                }
                doc.merged = assembleImage(width, height, depth, grey, map, true);
            }
        }
    }
    *out = doc;
    return true;
}

bool readPsdFile(const QString &path, PsdDocument *out, QString *error)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        if (error)
            *error = tr("Could not open %1.").arg(path);
        return false;
    }
    const QByteArray data = f.readAll();
    return readPsd(data, out, error);
}

QByteArray writePsd(const PsdDocument &doc, QString *error)
{
    auto fail = [&](const QString &m) {
        if (error)
            *error = m;
        return QByteArray();
    };
    if (doc.width <= 0 || doc.height <= 0)
        return fail(tr("The document size is invalid."));
    if (doc.depth != 8 && doc.depth != 16)
        return fail(tr("Unsupported bit depth."));
    const int maxDim = doc.large ? 300000 : 30000;
    if (doc.width > maxDim || doc.height > maxDim)
        return fail(tr("The image is too large for this file format."));

    Writer w;
    w.raw("8BPS", 4);
    w.u16(doc.large ? 2 : 1);
    for (int i = 0; i < 6; ++i)
        w.u8(0);
    w.u16(3); // Composite channels: RGB
    w.u32(quint32(doc.height));
    w.u32(quint32(doc.width));
    w.u16(unsigned(doc.depth));
    w.u16(3); // RGB
    w.u32(0); // Colour mode data
    w.u32(0); // Image resources

    // Layer and mask information
    QString err;
    const QByteArray info = doc.layers.isEmpty() ? QByteArray() : layerInfoBlock(doc, &err);
    Writer lm;
    if (doc.depth == 8) {
        lm.len(quint64(info.size()), doc.large);
        lm.raw(info);
        lm.u32(0); // Global layer mask info
    } else {
        lm.len(0, doc.large);
        lm.u32(0);
        if (!info.isEmpty())
            writeBlock(lm, "Lr16", info, doc.large, true);
    }
    w.len(quint64(lm.size()), doc.large);
    w.raw(lm.data());

    // Merged image data
    QImage merged = doc.merged;
    if (merged.isNull() || merged.size() != QSize(doc.width, doc.height)) {
        merged = QImage(doc.width, doc.height, QImage::Format_RGBA64);
        merged.fill(Qt::white);
    } else if (merged.format() != QImage::Format_RGBA64) {
        merged = merged.convertToFormat(QImage::Format_RGBA64);
    }
    // RLE: one table for all three planes, then the data.
    {
        const int h = doc.height, ww = doc.width, bpc = doc.depth / 8;
        QVector<QByteArray> rows;
        rows.reserve(3 * h);
        QByteArray rowBuf(ww * bpc, '\0');
        for (int ch = 0; ch < 3; ++ch) {
            for (int y = 0; y < h; ++y) {
                const quint16 *line = reinterpret_cast<const quint16 *>(merged.constScanLine(y));
                uchar *dst = reinterpret_cast<uchar *>(rowBuf.data());
                for (int x = 0; x < ww; ++x) {
                    // Composite over white where the pixel is translucent.
                    const unsigned a = line[x * 4 + 3];
                    const unsigned v = line[x * 4 + ch];
                    const unsigned over = (v * a + 65535u * (65535u - a) + 32767u) / 65535u;
                    if (doc.depth == 8) {
                        dst[x] = uchar(toByteSample(quint16(over)));
                    } else {
                        dst[x * 2] = uchar(over >> 8);
                        dst[x * 2 + 1] = uchar(over & 0xff);
                    }
                }
                rows.push_back(packBits(dst, ww * bpc));
            }
        }
        w.u16(1);
        for (const QByteArray &r : rows) {
            if (doc.large)
                w.u32(quint32(r.size()));
            else
                w.u16(unsigned(r.size()));
        }
        for (const QByteArray &r : rows)
            w.raw(r);
    }
    return w.data();
}

bool writePsdFile(const PsdDocument &doc, const QString &path, QString *error)
{
    const QByteArray bytes = writePsd(doc, error);
    if (bytes.isEmpty())
        return false;
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly) || f.write(bytes) != bytes.size() || !f.commit()) {
        if (error)
            *error = tr("Could not write %1.").arg(path);
        return false;
    }
    return true;
}

} // namespace wp::io::psd
