#include "io/brushes/AbrReader.h"

#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>
#include <QHash>

#include <algorithm>
#include <climits>
#include <cmath>
#include <cstring>

namespace wp {

namespace {

    QString tr(const char *text) { return QCoreApplication::translate("wp::Abr", text); }

    // A big-endian cursor over a byte range. Every read checks the range; after a
    // failed read `ok` is false and further reads return zeros.
    class Reader {
    public:
        Reader(const uchar *data, qint64 size, qint64 pos = 0)
            : m_data(data), m_size(size), m_pos(pos)
        {
        }

        bool ok() const { return m_ok; }
        qint64 pos() const { return m_pos; }
        qint64 size() const { return m_size; }
        qint64 remaining() const { return m_ok ? m_size - m_pos : 0; }
        const uchar *ptr() const { return m_data + m_pos; }

        bool seek(qint64 pos)
        {
            if (pos < 0 || pos > m_size)
                return fail();
            m_pos = pos;
            return true;
        }
        bool skip(qint64 n)
        {
            if (n < 0 || n > remaining())
                return fail();
            m_pos += n;
            return true;
        }
        quint32 u8()
        {
            if (remaining() < 1) {
                fail();
                return 0;
            }
            return m_data[m_pos++];
        }
        quint32 u16()
        {
            if (remaining() < 2) {
                fail();
                return 0;
            }
            const quint32 v = (quint32(m_data[m_pos]) << 8) | m_data[m_pos + 1];
            m_pos += 2;
            return v;
        }
        qint32 i16() { return qint16(u16()); }
        quint32 u32()
        {
            if (remaining() < 4) {
                fail();
                return 0;
            }
            const quint32 v = (quint32(m_data[m_pos]) << 24) | (quint32(m_data[m_pos + 1]) << 16)
                | (quint32(m_data[m_pos + 2]) << 8) | m_data[m_pos + 3];
            m_pos += 4;
            return v;
        }
        qint32 i32() { return qint32(u32()); }
        double f64()
        {
            if (remaining() < 8) {
                fail();
                return 0;
            }
            quint64 v = 0;
            for (int i = 0; i < 8; ++i)
                v = (v << 8) | m_data[m_pos + i];
            m_pos += 8;
            double d = 0;
            std::memcpy(&d, &v, 8);
            return d;
        }
        QByteArray bytes(qint64 n)
        {
            if (n < 0 || n > remaining() || n > INT_MAX) {
                fail();
                return {};
            }
            QByteArray b(reinterpret_cast<const char *>(m_data + m_pos), int(n));
            m_pos += n;
            return b;
        }
        // uint32 character count, then UTF-16BE characters (a trailing NUL is dropped).
        QString unicode()
        {
            const quint32 n = u32();
            if (!m_ok || n > 4096 || qint64(n) * 2 > remaining()) {
                fail();
                return {};
            }
            QString s;
            s.reserve(int(n));
            for (quint32 i = 0; i < n; ++i)
                s.append(QChar(ushort(u16())));
            while (s.endsWith(QChar(0)))
                s.chop(1);
            return s;
        }

    private:
        bool fail()
        {
            m_ok = false;
            return false;
        }
        const uchar *m_data;
        qint64 m_size;
        qint64 m_pos;
        bool m_ok = true;
    };

    // Result of decoding one sampled tip.
    struct Sample {
        QImage image;
        bool oversized = false;
    };

    // PackBits: decodes exactly `rowBytes` bytes from `in` (`inSize` bytes).
    bool unpackRow(const uchar *in, qint64 inSize, uchar *out, qint64 rowBytes)
    {
        qint64 i = 0, o = 0;
        while (o < rowBytes) {
            if (i >= inSize)
                return false;
            const int n = qint8(in[i++]);
            if (n >= 0) {
                const qint64 count = qint64(n) + 1;
                if (i + count > inSize || o + count > rowBytes)
                    return false;
                std::memcpy(out + o, in + i, size_t(count));
                i += count;
                o += count;
            } else if (n != -128) {
                const qint64 count = qint64(1) - n;
                if (i >= inSize || o + count > rowBytes)
                    return false;
                std::memset(out + o, in[i++], size_t(count));
                o += count;
            }
        }
        return true;
    }

    // Reads the pixel data of one tip: bounds as the file gave them, then depth,
    // compression and the data. Returns a null image when the tip is unusable.
    Sample readSample(Reader &r, int top, int left, int bottom, int right, int depth,
        int compression, qint64 &pixelBudget)
    {
        Sample s;
        const qint64 w = qint64(right) - left, h = qint64(bottom) - top;
        if (w <= 0 || h <= 0 || (depth != 8 && depth != 16) || (compression != 0 && compression != 1))
            return s;
        if (w > abr::kMaxTipSize || h > abr::kMaxTipSize || w * h > pixelBudget) {
            s.oversized = true;
            return s;
        }
        const qint64 bytesPerPixel = depth / 8;
        const qint64 rowBytes = w * bytesPerPixel;

        QByteArray raw;
        if (compression == 0) {
            if (rowBytes * h > r.remaining())
                return s;
            raw = r.bytes(rowBytes * h);
        } else {
            if (h * 2 > r.remaining())
                return s;
            QVector<quint32> lengths(qsizetype(h), 0u);
            for (auto &l : lengths)
                l = r.u16();
            if (!r.ok())
                return s;
            qint64 total = 0;
            for (quint32 l : lengths)
                total += l;
            if (total > r.remaining())
                return s;
            raw.resize(rowBytes * h);
            for (int y = 0; y < h; ++y) {
                const quint32 len = lengths[y];
                if (!unpackRow(r.ptr(), len, reinterpret_cast<uchar *>(raw.data()) + y * rowBytes,
                        rowBytes))
                    return s;
                r.skip(len);
            }
        }
        if (!r.ok())
            return s;

        QImage img(int(w), int(h), QImage::Format_Grayscale8);
        if (img.isNull())
            return s;
        const auto *src = reinterpret_cast<const uchar *>(raw.constData());
        for (int y = 0; y < h; ++y) {
            uchar *dst = img.scanLine(y);
            const uchar *row = src + y * rowBytes;
            for (int x = 0; x < w; ++x)
                dst[x] = row[x * bytesPerPixel]; // 16 bit: the high byte
        }
        pixelBudget -= w * h;
        if (img.width() > abr::kStoredTipSize || img.height() > abr::kStoredTipSize)
            img = img.scaled(abr::kStoredTipSize, abr::kStoredTipSize, Qt::KeepAspectRatio,
                Qt::SmoothTransformation);
        s.image = img;
        return s;
    }

    // ---- v1 / v2 -------------------------------------------------------------

    void readV12(Reader &r, int version, AbrFile &out)
    {
        const quint32 count = r.u16();
        if (!r.ok())
            return;
        qint64 budget = abr::kMaxTotalPixels;
        for (quint32 i = 0; i < count && r.ok(); ++i) {
            if (out.tips.size() >= abr::kMaxTips) {
                out.skippedBrushes += int(count - i);
                break;
            }
            const int type = r.i16();
            const quint32 size = r.u32();
            if (!r.ok() || qint64(size) > r.remaining())
                break;
            const qint64 next = r.pos() + size;
            if (type == 1) { // Computed (round) brush: numbers instead of a picture
                Reader br(r.ptr(), size);
                br.u32(); // misc
                AbrTip tip;
                tip.spacing = std::clamp(br.u16() / 100.0, 0.0, 10.0);
                if (version >= 2 && size > 14)
                    tip.name = br.unicode();
                const int diameter = br.i16(), roundness = br.i16(), angle = br.i16(), hardness = br.i16();
                if (br.ok() && diameter > 0 && diameter <= 5000) {
                    tip.diameter = diameter;
                    tip.roundness = std::clamp(roundness / 100.0, 0.05, 1.0);
                    tip.angle = std::clamp(angle, -180, 180);
                    tip.hardness = std::clamp(hardness / 100.0, 0.0, 1.0);
                    out.tips.push_back(tip);
                } else {
                    ++out.skippedBrushes;
                }
                r.seek(next);
                continue;
            }
            if (type != 2) {
                ++out.skippedBrushes;
                r.seek(next);
                continue;
            }
            Reader br(r.ptr(), size);
            br.u32(); // misc
            const int spacing = br.u16();
            QString name;
            if (version >= 2)
                name = br.unicode();
            br.u8(); // antialiasing
            for (int k = 0; k < 4; ++k)
                br.u16(); // Short bounds (the int bounds below are authoritative)
            const int top = br.i32(), left = br.i32(), bottom = br.i32(), right = br.i32();
            const int depth = br.i16();
            const int compression = int(br.u8());
            Sample s;
            if (br.ok())
                s = readSample(br, top, left, bottom, right, depth, compression, budget);
            if (s.image.isNull()) {
                ++out.skippedBrushes;
            } else {
                AbrTip tip;
                tip.name = name;
                tip.image = s.image;
                tip.spacing = std::clamp(spacing / 100.0, 0.0, 10.0);
                out.tips.push_back(tip);
            }
            r.seek(next);
        }
    }

    // ---- v6+ descriptors -----------------------------------------------------

    struct DescInfo {
        QString name;
        double spacing = 0.0;
        QString sampleId;
        bool spacingSet = false;
        double diameter = 0.0, hardness = 100.0, roundness = 100.0, angle = 0.0;
    };

    // A descriptor key or class id: uint32 length (0 = four characters) + ASCII.
    QString idString(Reader &r)
    {
        quint32 n = r.u32();
        if (n == 0)
            n = 4;
        if (!r.ok() || n > 256 || qint64(n) > r.remaining()) {
            r.seek(r.size() + 1); // Fails the reader
            return {};
        }
        return QString::fromLatin1(r.bytes(n));
    }

    struct DescParser {
        QVector<DescInfo> brushes;
        int budget = 20000; // Items parsed in total, against pathological nesting

        // Reads a value of the given OSType; `info` collects brush fields when
        // the value belongs to a brush descriptor.
        void value(Reader &r, const QByteArray &type, const QString &key, DescInfo *info, int depth)
        {
            if (!r.ok() || depth > 12 || --budget < 0) {
                r.seek(r.size() + 1);
                return;
            }
            if (type == "Objc" || type == "GlbO") {
                // A nested descriptor (e.g. the "Brsh" sampledBrush inside a preset) feeds the
                // enclosing brush; only the items of the top-level "Brsh" list start a brush.
                descriptor(r, depth + 1, false, info);
            } else if (type == "VlLs") {
                const quint32 n = r.u32();
                for (quint32 i = 0; i < n && r.ok(); ++i) {
                    const QByteArray t = r.bytes(4);
                    value(r, t, key, info, depth + 1);
                }
            } else if (type == "doub") {
                r.f64();
            } else if (type == "long") {
                r.u32();
            } else if (type == "bool") {
                r.u8();
            } else if (type == "TEXT") {
                const QString s = r.unicode();
                // Only the preset's own name (depth 1) and the first sampledBrush count: a later
                // dual-brush or texture descriptor must not replace them.
                if (info && key == QLatin1String("Nm  ") && depth == 1)
                    info->name = s;
                else if (info && key == QLatin1String("sampledData") && info->sampleId.isEmpty())
                    info->sampleId = s;
            } else if (type == "UntF") {
                r.skip(4);
                const double v = r.f64();
                if (info && std::isfinite(v)) {
                    if (key == QLatin1String("Dmtr") && info->diameter <= 0)
                        info->diameter = v;
                    else if (key == QLatin1String("Hrdn"))
                        info->hardness = v;
                    else if (key == QLatin1String("Rndn"))
                        info->roundness = v;
                    else if (key == QLatin1String("Angl"))
                        info->angle = v;
                }
                if (info && key == QLatin1String("Spcn") && !info->spacingSet) {
                    info->spacing = std::clamp(v / 100.0, 0.0, 10.0);
                    info->spacingSet = true;
                }
            } else if (type == "enum") {
                idString(r);
                idString(r);
            } else if (type == "type" || type == "GlbC" || type == "Clss") {
                r.unicode();
                idString(r);
            } else if (type == "comp") {
                r.skip(8);
            } else if (type == "alis") {
                const quint32 n = r.u32();
                r.skip(n);
            } else if (type == "UnFl") {
                unitFloats(r);
            } else if (type == "ObAr") {
                r.u32(); // Version
                r.unicode();
                idString(r);
                const quint32 n = r.u32();
                for (quint32 i = 0; i < n && r.ok(); ++i) {
                    idString(r); // Key
                    const QByteArray t = r.bytes(4);
                    if (t != "UnFl") {
                        r.seek(r.size() + 1);
                        break;
                    }
                    unitFloats(r);
                }
            } else if (type == "obj ") {
                r.seek(r.size() + 1); // Reference: not needed, stop here
            } else if (type == "tdta") {
                const quint32 n = r.u32();
                r.skip(n);
            } else {
                r.seek(r.size() + 1); // Unknown type: cannot continue
            }
        }

        // Unit float array: unit OSType, count, then that many doubles.
        static void unitFloats(Reader &r)
        {
            r.skip(4);
            const quint32 n = r.u32();
            if (!r.ok() || qint64(n) * 8 > r.remaining()) {
                r.seek(r.size() + 1);
                return;
            }
            r.skip(qint64(n) * 8);
        }

        void descriptor(Reader &r, int depth, bool brushDescriptor, DescInfo *parent)
        {
            if (--budget < 0) {
                r.seek(r.size() + 1);
                return;
            }
            r.unicode(); // Name
            idString(r); // Class id
            const quint32 n = r.u32();
            DescInfo local;
            DescInfo *info = brushDescriptor ? &local : parent;
            for (quint32 i = 0; i < n && r.ok(); ++i) {
                const QString key = idString(r);
                const QByteArray type = r.bytes(4);
                value(r, type, key, info, depth);
            }
            if (brushDescriptor && r.ok())
                brushes.push_back(local);
        }
    };

    // The "Brsh" list holds one descriptor per brush; they carry "Nm  ", "Spcn" and
    // "sampledData" (the key of the sample). Anything unreadable is ignored.
    // The list items are Objc descriptors: parse them as brush descriptors.
    QVector<DescInfo> parseDesc(const uchar *data, qint64 size)
    {
        DescParser p;
        Reader r(data, size);
        if (r.u32() != 16) // Descriptor version
            return {};
        r.unicode();
        idString(r);
        const quint32 n = r.u32();
        for (quint32 i = 0; i < n && r.ok(); ++i) {
            const QString key = idString(r);
            const QByteArray type = r.bytes(4);
            if (key == QLatin1String("Brsh") && type == "VlLs") {
                const quint32 count = r.u32();
                for (quint32 k = 0; k < count && r.ok() && k < 100000; ++k) {
                    const QByteArray t = r.bytes(4);
                    if (t == "Objc" || t == "GlbO")
                        p.descriptor(r, 1, true, nullptr);
                    else
                        p.value(r, t, key, nullptr, 1);
                }
            } else {
                p.value(r, type, key, nullptr, 1);
            }
        }
        return p.brushes;
    }

    // ---- v6+ -----------------------------------------------------------------

    struct SampItem {
        QString key;
        AbrTip tip;
    };

    void readSamp(const uchar *data, qint64 size, int subVersion, AbrFile &out,
        QVector<SampItem> &items, qint64 &budget)
    {
        Reader r(data, size);
        while (r.remaining() >= 4) {
            const quint32 len = r.u32();
            if (!r.ok() || qint64(len) > r.remaining())
                break;
            const qint64 itemStart = r.pos();
            const qint64 next = itemStart + len + ((4 - (len & 3)) & 3);
            if (items.size() + out.skippedBrushes >= abr::kMaxTips) {
                ++out.skippedBrushes;
                break;
            }
            Reader ir(r.ptr(), len);
            const int keyLen = int(ir.u8());
            QByteArray keyBytes = ir.bytes(keyLen);
            while (keyBytes.endsWith('\0')) // Pascal UUID keys carry a trailing NUL
                keyBytes.chop(1);
            const QString key = QString::fromLatin1(keyBytes);
            ir.skip(subVersion == 1 ? 10 : 264);
            const int top = ir.i32(), left = ir.i32(), bottom = ir.i32(), right = ir.i32();
            const int depth = ir.i16();
            const int compression = int(ir.u8());
            Sample s;
            if (ir.ok())
                s = readSample(ir, top, left, bottom, right, depth, compression, budget);
            if (s.image.isNull()) {
                ++out.skippedBrushes;
            } else {
                SampItem item;
                item.key = key;
                item.tip.image = s.image;
                items.push_back(item);
            }
            if (next > size)
                break;
            r.seek(next);
        }
    }

    void readV6(Reader &r, int subVersion, AbrFile &out)
    {
        QVector<SampItem> items;
        QVector<DescInfo> descs;
        qint64 pixelBudget = abr::kMaxTotalPixels; // Shared by every samp block of the file
        while (r.remaining() >= 12) {
            const QByteArray sig = r.bytes(4);
            const QByteArray key = r.bytes(4);
            const quint32 len = r.u32();
            if (sig != "8BIM" || qint64(len) > r.remaining())
                break;
            if (key == "samp")
                readSamp(r.ptr(), len, subVersion, out, items, pixelBudget);
            else if (key == "desc")
                descs = parseDesc(r.ptr(), len);
            r.skip(len);
            r.skip(std::min<qint64>((4 - (len & 3)) & 3, r.remaining())); // Padding
        }
        QHash<QString, DescInfo> byId;
        for (const DescInfo &d : descs)
            if (!d.sampleId.isEmpty())
                byId.insert(d.sampleId, d);
        for (SampItem &item : items) {
            const auto it = byId.constFind(item.key);
            if (it != byId.constEnd()) {
                item.tip.name = it->name;
                item.tip.spacing = it->spacing;
            }
            out.tips.push_back(item.tip);
        }
        // Brushes of the list that name no sample are computed round ones.
        for (const DescInfo &d : std::as_const(descs)) {
            if (!d.sampleId.isEmpty() || d.diameter <= 0 || d.diameter > 5000
                || out.tips.size() >= abr::kMaxTips)
                continue;
            AbrTip tip;
            tip.name = d.name;
            tip.spacing = d.spacing;
            tip.diameter = d.diameter;
            tip.hardness = std::clamp(d.hardness / 100.0, 0.0, 1.0);
            tip.roundness = std::clamp(d.roundness / 100.0, 0.05, 1.0);
            tip.angle = std::clamp(d.angle, -180.0, 180.0);
            out.tips.push_back(tip);
        }
    }

} // namespace

AbrFile readAbr(const QByteArray &bytes)
{
    AbrFile out;
    Reader r(reinterpret_cast<const uchar *>(bytes.constData()), bytes.size());
    const int version = r.i16();
    if (!r.ok()) {
        out.error = tr("The brush file is too short.");
        return out;
    }
    out.version = version;
    if (version == 1 || version == 2) {
        readV12(r, version, out);
    } else if (version >= 6 && version <= 16) {
        const int sub = r.i16();
        if (!r.ok()) {
            out.error = tr("The brush file is too short.");
            return out;
        }
        readV6(r, sub, out);
    } else {
        out.error = tr("Not a Photoshop brush file (version %1).").arg(version);
        return out;
    }
    if (out.tips.isEmpty())
        out.error = out.skippedBrushes > 0
            ? tr("The brush file has no usable sampled brushes (%1 skipped).").arg(out.skippedBrushes)
            : tr("The brush file contains no brushes.");
    return out;
}

AbrFile readAbrFile(const QString &path)
{
    AbrFile out;
    // Regular files only (a FIFO or device would block or never end), and read a bounded
    // amount instead of trusting size() (the file may grow between the check and the read).
    if (!QFileInfo(path).isFile()) {
        out.error = tr("The brush file could not be read.");
        return out;
    }
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        out.error = f.errorString();
        return out;
    }
    constexpr qint64 kMaxFile = 512LL * 1024 * 1024;
    const QByteArray data = f.read(kMaxFile + 1);
    if (data.size() > kMaxFile) {
        out.error = tr("The brush file is too large.");
        return out;
    }
    return readAbr(data);
}

} // namespace wp
