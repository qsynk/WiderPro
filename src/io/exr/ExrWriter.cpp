#include "io/exr/ExrWriter.h"

#include <QCoreApplication>
#include <QSaveFile>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace wp::io {

namespace {

QString tr(const char *s)
{
    return QCoreApplication::translate("wp::io::Exr", s);
}

void putU32(QByteArray &b, quint32 v)
{
    for (int i = 0; i < 4; ++i)
        b.append(char((v >> (8 * i)) & 0xff));
}

void putAttr(QByteArray &b, const char *name, const char *type, const QByteArray &value)
{
    b.append(name);
    b.append('\0');
    b.append(type);
    b.append('\0');
    putU32(b, quint32(value.size()));
    b.append(value);
}

QByteArray box2i(int x0, int y0, int x1, int y1)
{
    QByteArray v;
    putU32(v, quint32(x0));
    putU32(v, quint32(y0));
    putU32(v, quint32(x1));
    putU32(v, quint32(y1));
    return v;
}

QByteArray floatBytes(float f)
{
    quint32 u;
    std::memcpy(&u, &f, 4);
    QByteArray v;
    putU32(v, u);
    return v;
}

const std::vector<float> &srgbToLinear16()
{
    static const std::vector<float> table = [] {
        std::vector<float> t(65536);
        for (int i = 0; i < 65536; ++i) {
            const double c = i / 65535.0;
            const double lin = c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4);
            t[size_t(i)] = float(lin);
        }
        return t;
    }();
    return table;
}

constexpr int kZipLines = 16;

// OpenEXR ZIP: reorder bytes (even indices first) and delta-predict, then deflate.
QByteArray zipCompress(const QByteArray &raw)
{
    const int n = raw.size();
    QByteArray tmp(n, '\0');
    const uchar *src = reinterpret_cast<const uchar *>(raw.constData());
    uchar *t1 = reinterpret_cast<uchar *>(tmp.data());
    const int half = (n + 1) / 2;
    for (int i = 0; i < n; ++i)
        t1[(i & 1) ? half + i / 2 : i / 2] = src[i];
    if (n > 1) {
        int p = t1[0];
        for (int i = 1; i < n; ++i) {
            const int d = int(t1[i]) - p + (128 + 256);
            p = t1[i];
            t1[i] = uchar(d & 0xff);
        }
    }
    const QByteArray z = qCompress(tmp, 6); // 4-byte length prefix + zlib stream
    return z.mid(4);
}

bool zipDecompress(const QByteArray &packed, int rawSize, QByteArray *out)
{
    QByteArray z;
    z.append(char((rawSize >> 24) & 0xff));
    z.append(char((rawSize >> 16) & 0xff));
    z.append(char((rawSize >> 8) & 0xff));
    z.append(char(rawSize & 0xff));
    z.append(packed);
    QByteArray tmp = qUncompress(z);
    if (tmp.size() != rawSize)
        return false;
    uchar *t = reinterpret_cast<uchar *>(tmp.data());
    for (int i = 1; i < rawSize; ++i)
        t[i] = uchar(t[i - 1] + t[i] - 128);
    out->resize(rawSize);
    uchar *dst = reinterpret_cast<uchar *>(out->data());
    const int half = (rawSize + 1) / 2;
    for (int i = 0; i < rawSize; ++i)
        dst[i] = t[(i & 1) ? half + i / 2 : i / 2];
    return true;
}

} // namespace

quint16 floatToHalf(float f)
{
    quint32 x;
    std::memcpy(&x, &f, 4);
    const quint32 sign = (x >> 16) & 0x8000u;
    int exp = int((x >> 23) & 0xff);
    quint32 mant = x & 0x7fffffu;
    if (exp == 0xff) // Inf / NaN
        return quint16(sign | 0x7c00u | (mant ? 0x200u : 0u));
    exp = exp - 127 + 15;
    if (exp >= 0x1f)
        return quint16(sign | 0x7c00u); // Overflow to infinity
    if (exp <= 0) {
        if (exp < -10)
            return quint16(sign);
        mant |= 0x800000u;
        const int shift = 14 - exp;
        quint32 half = mant >> shift;
        const quint32 rem = mant & ((1u << shift) - 1);
        const quint32 mid = 1u << (shift - 1);
        if (rem > mid || (rem == mid && (half & 1)))
            ++half;
        return quint16(sign | half);
    }
    quint32 h = sign | (quint32(exp) << 10) | (mant >> 13);
    const quint32 rem = mant & 0x1fffu;
    if (rem > 0x1000u || (rem == 0x1000u && (h & 1)))
        ++h; // May carry into the exponent, which is correct
    return quint16(h);
}

float halfToFloat(quint16 h)
{
    const quint32 sign = quint32(h & 0x8000u) << 16;
    const quint32 exp = (h >> 10) & 0x1f;
    const quint32 mant = h & 0x3ffu;
    quint32 x;
    if (exp == 0) {
        if (mant == 0) {
            x = sign;
        } else {
            float f = float(mant) * (1.0f / 16777216.0f); // 2^-24
            if (sign)
                f = -f;
            return f;
        }
    } else if (exp == 0x1f) {
        x = sign | 0x7f800000u | (mant << 13);
    } else {
        x = sign | ((exp + 112) << 23) | (mant << 13);
    }
    float f;
    std::memcpy(&f, &x, 4);
    return f;
}

QByteArray encodeExr(const QImage &image, const ExrOptions &options)
{
    if (image.isNull())
        return {};
    const QImage src = image.format() == QImage::Format_RGBA64
        ? image
        : image.convertToFormat(QImage::Format_RGBA64);
    const int w = src.width(), h = src.height();
    const bool zip = options.compression == ExrCompression::Zip;
    const int linesPerBlock = zip ? kZipLines : 1;
    const int blocks = (h + linesPerBlock - 1) / linesPerBlock;

    QByteArray out;
    out.append("\x76\x2f\x31\x01", 4);
    putU32(out, 2); // Version 2, scanline, single part

    // Channels in alphabetical order: A, B, G, R (all HALF).
    QByteArray chlist;
    for (const char *name : { "A", "B", "G", "R" }) {
        chlist.append(name);
        chlist.append('\0');
        putU32(chlist, 1); // HALF
        chlist.append('\0'); // pLinear
        chlist.append(QByteArray(3, '\0'));
        putU32(chlist, 1);
        putU32(chlist, 1);
    }
    chlist.append('\0');
    putAttr(out, "channels", "chlist", chlist);
    putAttr(out, "compression", "compression", QByteArray(1, char(int(options.compression))));
    putAttr(out, "dataWindow", "box2i", box2i(0, 0, w - 1, h - 1));
    putAttr(out, "displayWindow", "box2i", box2i(0, 0, w - 1, h - 1));
    putAttr(out, "lineOrder", "lineOrder", QByteArray(1, '\0'));
    putAttr(out, "pixelAspectRatio", "float", floatBytes(1.0f));
    {
        QByteArray c;
        c.append(floatBytes(0.0f));
        c.append(floatBytes(0.0f));
        putAttr(out, "screenWindowCenter", "v2f", c);
    }
    putAttr(out, "screenWindowWidth", "float", floatBytes(1.0f));
    out.append('\0'); // End of header

    // Offset table is filled in once the block sizes are known.
    const qint64 tablePos = out.size();
    out.append(QByteArray(blocks * 8, '\0'));

    const std::vector<float> &lut = srgbToLinear16();
    const qint64 lineBytes = qint64(w) * 2 * 4;
    QByteArray block;
    for (int b = 0; b < blocks; ++b) {
        const int y0 = b * linesPerBlock;
        const int y1 = std::min(h, y0 + linesPerBlock);
        block.resize(int(lineBytes * (y1 - y0)));
        uchar *dst = reinterpret_cast<uchar *>(block.data());
        for (int y = y0; y < y1; ++y) {
            const quint16 *line = reinterpret_cast<const quint16 *>(src.constScanLine(y));
            uchar *row = dst + qint64(y - y0) * lineBytes;
            uchar *rowA = row;
            uchar *rowB = row + w * 2;
            uchar *rowG = row + w * 4;
            uchar *rowR = row + w * 6;
            for (int x = 0; x < w; ++x) {
                const quint16 *px = line + x * 4;
                const float a = px[3] / 65535.0f;
                float c[3];
                for (int k = 0; k < 3; ++k) {
                    const float v = options.linear ? lut[px[k]] : px[k] / 65535.0f;
                    c[k] = v * a;
                }
                const quint16 hr = floatToHalf(c[0]);
                const quint16 hg = floatToHalf(c[1]);
                const quint16 hb = floatToHalf(c[2]);
                const quint16 ha = floatToHalf(a);
                auto store = [x](uchar *p, quint16 v) {
                    p[x * 2] = uchar(v & 0xff);
                    p[x * 2 + 1] = uchar(v >> 8);
                };
                store(rowA, ha);
                store(rowB, hb);
                store(rowG, hg);
                store(rowR, hr);
            }
        }
        QByteArray payload = block;
        if (zip) {
            const QByteArray z = zipCompress(block);
            if (z.size() < block.size())
                payload = z; // Otherwise stored uncompressed, as the format specifies
        }
        const quint64 offset = quint64(out.size());
        for (int i = 0; i < 8; ++i)
            out[int(tablePos) + b * 8 + i] = char((offset >> (8 * i)) & 0xff);
        putU32(out, quint32(y0));
        putU32(out, quint32(payload.size()));
        out.append(payload);
    }
    return out;
}

bool writeExr(const QImage &image, const QString &path, const ExrOptions &options, QString *error)
{
    const QByteArray bytes = encodeExr(image, options);
    QSaveFile f(path);
    if (bytes.isEmpty() || !f.open(QIODevice::WriteOnly) || f.write(bytes) != bytes.size()
        || !f.commit()) {
        if (error)
            *error = tr("Could not write %1.").arg(path);
        return false;
    }
    return true;
}

bool decodeExr(const QByteArray &data, ExrImage *out, QString *error)
{
    auto fail = [&](const QString &m) {
        if (error)
            *error = m;
        return false;
    };
    const uchar *d = reinterpret_cast<const uchar *>(data.constData());
    const qint64 size = data.size();
    if (size < 8 || std::memcmp(d, "\x76\x2f\x31\x01", 4) != 0)
        return fail(tr("This is not an OpenEXR file."));
    auto u32 = [&](qint64 p) {
        return quint32(d[p]) | (quint32(d[p + 1]) << 8) | (quint32(d[p + 2]) << 16)
            | (quint32(d[p + 3]) << 24);
    };
    // Reads a NUL-terminated string that must end before `limit`.
    auto cstr = [&](qint64 &pos, qint64 limit, QByteArray *s) {
        if (pos < 0 || pos >= limit)
            return false;
        const void *z = std::memchr(d + pos, 0, size_t(limit - pos));
        if (!z)
            return false;
        const qint64 n = static_cast<const uchar *>(z) - (d + pos);
        *s = QByteArray(reinterpret_cast<const char *>(d + pos), int(n));
        pos += n + 1;
        return true;
    };
    qint64 p = 8;
    qint64 x0 = 0, y0 = 0, x1 = -1, y1 = -1;
    int compression = -1;
    QVector<QByteArray> channelNames;
    while (p < size && d[p] != 0) {
        QByteArray name, type;
        if (!cstr(p, size, &name) || !cstr(p, size, &type))
            return fail(tr("The header is truncated."));
        if (p + 4 > size)
            return fail(tr("The header is truncated."));
        const qint64 len = u32(p);
        p += 4;
        if (len > size - p)
            return fail(tr("The header is truncated."));
        if (name == "dataWindow" && len == 16) {
            x0 = qint32(u32(p));
            y0 = qint32(u32(p + 4));
            x1 = qint32(u32(p + 8));
            y1 = qint32(u32(p + 12));
        } else if (name == "compression" && len == 1) {
            compression = d[p];
        } else if (name == "channels") {
            qint64 q = p;
            while (q < p + len && d[q] != 0) {
                QByteArray cn;
                if (!cstr(q, p + len, &cn) || q + 16 > p + len)
                    return fail(tr("The header is truncated."));
                q += 16;
                channelNames.push_back(cn);
                if (channelNames.size() > 64)
                    return fail(tr("Unsupported OpenEXR channels."));
            }
        }
        p += len;
    }
    ++p; // End-of-header byte
    const qint64 w64 = x1 - x0 + 1, h64 = y1 - y0 + 1;
    if (w64 <= 0 || h64 <= 0 || (compression != 0 && compression != 3))
        return fail(tr("Unsupported OpenEXR file."));
    if (channelNames.size() != 4)
        return fail(tr("Unsupported OpenEXR channels."));
    // Bound the allocation: at most 64 Mpixel, and no more than the file could possibly
    // encode (zlib expands at most ~1000:1; uncompressed data must be present).
    if (w64 > 0x7fffff || h64 > 0x7fffff || w64 * h64 > (qint64(1) << 26)
        || w64 * h64 * 8 > size * (compression == 3 ? 1100 : 1) + 4096)
        return fail(tr("The image size is invalid or does not fit the file."));
    const int w = int(w64), h = int(h64);
    const int linesPerBlock = compression == 3 ? kZipLines : 1;
    const int blocks = (h + linesPerBlock - 1) / linesPerBlock;
    if (qint64(blocks) * 8 > size - p)
        return fail(tr("The offset table is truncated."));
    out->width = w;
    out->height = h;
    out->compression = compression;
    out->rgba.assign(size_t(w) * h * 4, 0.0f);
    for (int b = 0; b < blocks; ++b) {
        const qint64 table = p + qint64(b) * 8;
        if (table + 8 > size)
            return fail(tr("The offset table is truncated."));
        const quint64 off64 = quint64(u32(table)) | (quint64(u32(table + 4)) << 32);
        if (off64 > quint64(size) || qint64(off64) < p || qint64(off64) > size - 8)
            return fail(tr("A pixel block is outside the file."));
        const qint64 off = qint64(off64);
        const qint64 yRel = qint64(qint32(u32(off))) - y0;
        if (yRel < 0 || yRel >= h)
            return fail(tr("A pixel block has an invalid scanline."));
        const int y = int(yRel);
        const qint64 n = u32(off + 4);
        if (n > size - off - 8)
            return fail(tr("A pixel block is truncated."));
        const int lines = std::min(linesPerBlock, h - y);
        const int rawSize = lines * w * 2 * 4;
        QByteArray raw;
        const QByteArray payload(reinterpret_cast<const char *>(d + off + 8), int(n));
        if (n == rawSize)
            raw = payload;
        else if (compression != 3 || !zipDecompress(payload, rawSize, &raw))
            return fail(tr("A pixel block is damaged."));
        const uchar *r = reinterpret_cast<const uchar *>(raw.constData());
        for (int l = 0; l < lines; ++l) {
            for (int c = 0; c < 4; ++c) { // File order A, B, G, R
                const int outC = c == 0 ? 3 : (c == 1 ? 2 : (c == 2 ? 1 : 0));
                const uchar *row = r + (qint64(l) * 4 + c) * w * 2;
                for (int x = 0; x < w; ++x) {
                    const quint16 hv = quint16(row[x * 2] | (row[x * 2 + 1] << 8));
                    out->rgba[(size_t(y + l) * w + x) * 4 + outC] = halfToFloat(hv);
                }
            }
        }
    }
    return true;
}

} // namespace wp::io
