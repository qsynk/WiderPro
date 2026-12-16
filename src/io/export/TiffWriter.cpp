#include "io/export/TiffWriter.h"

#include <QCoreApplication>
#include <QSaveFile>

#include <algorithm>
#include <vector>

namespace wp::io {

namespace {

QString tr(const char *s)
{
    return QCoreApplication::translate("wp::io::Tiff", s);
}

class BitWriter {
public:
    void put(unsigned code, int bits)
    {
        m_acc = (m_acc << bits) | code;
        m_n += bits;
        while (m_n >= 8) {
            m_out.append(char((m_acc >> (m_n - 8)) & 0xff));
            m_n -= 8;
        }
        m_acc &= (1u << m_n) - 1;
    }
    QByteArray finish()
    {
        if (m_n > 0)
            m_out.append(char((m_acc << (8 - m_n)) & 0xff));
        m_n = 0;
        return m_out;
    }

private:
    QByteArray m_out;
    quint32 m_acc = 0;
    int m_n = 0;
};

void le16(QByteArray &b, unsigned v)
{
    b.append(char(v & 0xff));
    b.append(char((v >> 8) & 0xff));
}

void le32(QByteArray &b, quint32 v)
{
    le16(b, v & 0xffff);
    le16(b, v >> 16);
}

struct Entry {
    quint16 tag;
    quint16 type; // 3 SHORT, 4 LONG
    quint32 count;
    quint32 value; // Inline value or offset
};

} // namespace

QByteArray tiffLzwEncode(const QByteArray &data)
{
    constexpr int kClear = 256, kEoi = 257, kFirst = 258, kMaxCode = 4095;
    constexpr int kHash = 16384;
    std::vector<quint32> keys(kHash, 0xffffffffu);
    std::vector<quint16> vals(kHash, 0);
    BitWriter bw;
    int nbits = 9, maxcode = 511, freeEnt = kFirst;
    bw.put(kClear, nbits);
    if (data.isEmpty()) {
        bw.put(kEoi, nbits);
        return bw.finish();
    }
    const uchar *s = reinterpret_cast<const uchar *>(data.constData());
    int w = s[0];
    for (int i = 1; i < data.size(); ++i) {
        const int c = s[i];
        const quint32 key = (quint32(w) << 8) | quint32(c);
        unsigned h = (key * 2654435761u) >> 18; // 14 bits
        bool found = false;
        while (keys[h] != 0xffffffffu) {
            if (keys[h] == key) {
                w = vals[h];
                found = true;
                break;
            }
            h = (h + 1) & (kHash - 1);
        }
        if (found)
            continue;
        bw.put(unsigned(w), nbits);
        keys[h] = key;
        vals[h] = quint16(freeEnt);
        ++freeEnt;
        if (freeEnt == kMaxCode - 1) {
            bw.put(kClear, nbits);
            std::fill(keys.begin(), keys.end(), 0xffffffffu);
            nbits = 9;
            maxcode = 511;
            freeEnt = kFirst;
        } else if (freeEnt > maxcode) {
            ++nbits;
            maxcode = (1 << nbits) - 1;
        }
        w = c;
    }
    bw.put(unsigned(w), nbits);
    // The decoder adds an entry for this last code too; widen if that crosses a boundary.
    ++freeEnt;
    if (freeEnt > maxcode && nbits < 12)
        ++nbits;
    bw.put(kEoi, nbits);
    return bw.finish();
}

QByteArray tiffLzwDecode(const QByteArray &data, int expectedSize)
{
    struct Ent {
        int prefix;
        uchar ch;
        int length;
    };
    std::vector<Ent> table(4096);
    for (int i = 0; i < 256; ++i)
        table[size_t(i)] = { -1, uchar(i), 1 };
    QByteArray out;
    if (expectedSize < 0)
        return out;
    out.reserve(expectedSize);
    const uchar *d = reinterpret_cast<const uchar *>(data.constData());
    const qint64 totalBits = qint64(data.size()) * 8;
    qint64 bitPos = 0;
    int nbits = 9, next = 258, prev = -1;
    auto readCode = [&]() -> int {
        if (bitPos + nbits > totalBits)
            return 257;
        int v = 0;
        for (int i = 0; i < nbits; ++i, ++bitPos)
            v = (v << 1) | ((d[bitPos >> 3] >> (7 - (bitPos & 7))) & 1);
        return v;
    };
    auto emitString = [&](int code) {
        const int len = table[size_t(code)].length;
        const int base = out.size();
        out.resize(base + len);
        int c = code;
        for (int i = len - 1; i >= 0; --i) {
            out[base + i] = char(table[size_t(c)].ch);
            c = table[size_t(c)].prefix;
        }
        return uchar(out[base]);
    };
    for (;;) {
        const int code = readCode();
        if (code == 257)
            break;
        if (code == 256) {
            nbits = 9;
            next = 258;
            prev = -1;
            continue;
        }
        if (prev < 0) {
            if (code > 255)
                break; // Corrupt: the first code after a clear must be a literal
            emitString(code);
            prev = code;
            continue;
        }
        // A valid code is already in the table, or is the one about to be added (KwKwK).
        // The table holds 4096 entries: anything else is a corrupt stream.
        if (code > next || next >= 4096)
            break;
        uchar first;
        if (code < next) {
            first = emitString(code);
        } else {
            // KwKwK: the string for `code` is prev + first char of prev
            int p = prev;
            while (table[size_t(p)].prefix >= 0)
                p = table[size_t(p)].prefix;
            first = table[size_t(p)].ch;
            table[size_t(next)] = { prev, first, table[size_t(prev)].length + 1 };
            ++next;
            emitString(code);
            if (next == 511 || next == 1023 || next == 2047)
                ++nbits;
            prev = code;
            continue;
        }
        table[size_t(next)] = { prev, first, table[size_t(prev)].length + 1 };
        ++next;
        if (next == 511 || next == 1023 || next == 2047)
            ++nbits;
        prev = code;
        if (out.size() >= expectedSize)
            break;
    }
    return out;
}

QByteArray encodeTiff16(const QImage &image, bool withAlpha, bool lzw)
{
    if (image.isNull())
        return {};
    const QImage src = image.format() == QImage::Format_RGBA64
        ? image
        : image.convertToFormat(QImage::Format_RGBA64);
    const int w = src.width(), h = src.height();
    const int spp = withAlpha ? 4 : 3;
    const qint64 rowBytes = qint64(w) * spp * 2;
    const int rowsPerStrip = int(std::clamp<qint64>((qint64(1) << 17) / std::max<qint64>(1, rowBytes), 1, h));
    const int strips = (h + rowsPerStrip - 1) / rowsPerStrip;

    QByteArray out;
    out.append("II", 2);
    le16(out, 42);
    le32(out, 8);
    std::vector<quint32> offsets, counts;
    QByteArray row(int(rowBytes), '\0');
    for (int s = 0; s < strips; ++s) {
        const int y0 = s * rowsPerStrip;
        const int y1 = std::min(h, y0 + rowsPerStrip);
        QByteArray strip;
        strip.reserve(int(rowBytes) * (y1 - y0));
        for (int y = y0; y < y1; ++y) {
            const quint16 *line = reinterpret_cast<const quint16 *>(src.constScanLine(y));
            // Build samples in file (little-endian) order, then apply the predictor.
            std::vector<quint16> samples(size_t(w) * spp);
            for (int x = 0; x < w; ++x)
                for (int k = 0; k < spp; ++k)
                    samples[size_t(x) * spp + k] = line[x * 4 + k];
            if (lzw)
                for (size_t i = samples.size(); i-- > size_t(spp);)
                    samples[i] = quint16(samples[i] - samples[i - spp]);
            uchar *bytes = reinterpret_cast<uchar *>(row.data());
            for (size_t i = 0; i < samples.size(); ++i) {
                bytes[i * 2] = uchar(samples[i] & 0xff);
                bytes[i * 2 + 1] = uchar(samples[i] >> 8);
            }
            strip.append(row);
        }
        const QByteArray payload = lzw ? tiffLzwEncode(strip) : strip;
        offsets.push_back(quint32(out.size()));
        counts.push_back(quint32(payload.size()));
        out.append(payload);
        if (out.size() % 2)
            out.append('\0');
    }
    // Out-of-line arrays
    const quint32 bitsOffset = quint32(out.size());
    for (int i = 0; i < spp; ++i)
        le16(out, 16);
    const quint32 sampleFormatOffset = quint32(out.size());
    for (int i = 0; i < spp; ++i)
        le16(out, 1);
    const quint32 offsetsOffset = quint32(out.size());
    for (quint32 o : offsets)
        le32(out, o);
    const quint32 countsOffset = quint32(out.size());
    for (quint32 c : counts)
        le32(out, c);

    std::vector<Entry> entries;
    entries.push_back({ 256, 4, 1, quint32(w) });
    entries.push_back({ 257, 4, 1, quint32(h) });
    entries.push_back({ 258, 3, quint32(spp), bitsOffset });
    entries.push_back({ 259, 3, 1, lzw ? 5u : 1u });
    entries.push_back({ 262, 3, 1, 2 });
    entries.push_back({ 273, 4, quint32(strips), strips == 1 ? offsets[0] : offsetsOffset });
    entries.push_back({ 277, 3, 1, quint32(spp) });
    entries.push_back({ 278, 3, 1, quint32(rowsPerStrip) });
    entries.push_back({ 279, 4, quint32(strips), strips == 1 ? counts[0] : countsOffset });
    entries.push_back({ 284, 3, 1, 1 });
    if (lzw)
        entries.push_back({ 317, 3, 1, 2 }); // Horizontal differencing
    if (withAlpha)
        entries.push_back({ 338, 3, 1, 2 }); // Unassociated alpha
    entries.push_back({ 339, 3, quint32(spp), sampleFormatOffset });
    std::sort(entries.begin(), entries.end(), [](const Entry &a, const Entry &b) { return a.tag < b.tag; });

    const quint32 ifdOffset = quint32(out.size());
    le16(out, unsigned(entries.size()));
    for (const Entry &e : entries) {
        le16(out, e.tag);
        le16(out, e.type);
        le32(out, e.count);
        if (e.type == 3 && e.count == 1) {
            le16(out, e.value);
            le16(out, 0);
        } else {
            le32(out, e.value);
        }
    }
    le32(out, 0); // No further IFD
    // Patch the IFD offset in the header
    for (int i = 0; i < 4; ++i)
        out[4 + i] = char((ifdOffset >> (8 * i)) & 0xff);
    return out;
}

bool writeTiff16(
    const QImage &image, const QString &path, bool withAlpha, bool lzw, QString *error)
{
    const QByteArray bytes = encodeTiff16(image, withAlpha, lzw);
    QSaveFile f(path);
    if (bytes.isEmpty() || !f.open(QIODevice::WriteOnly) || f.write(bytes) != bytes.size()
        || !f.commit()) {
        if (error)
            *error = tr("Could not write %1.").arg(path);
        return false;
    }
    return true;
}

} // namespace wp::io
