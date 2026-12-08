#include "io/export/GifEncoder.h"

#include <QIODevice>
#include <QObject>

#include <algorithm>
#include <cmath>

namespace wp::io {

namespace {

constexpr int kBins = 32768; // RGB555

inline int binOf(int r, int g, int b)
{
    return ((r >> 3) << 10) | ((g >> 3) << 5) | (b >> 3);
}

struct Bin {
    std::uint64_t count = 0;
    std::uint64_t r = 0, g = 0, b = 0;
};

struct Box {
    std::vector<int> bins;
    std::uint64_t total = 0;
    int minC[3] = { 255, 255, 255 };
    int maxC[3] = { 0, 0, 0 };
    int widestChannel() const
    {
        int best = 0, range = -1;
        for (int c = 0; c < 3; ++c)
            if (maxC[c] - minC[c] > range) {
                range = maxC[c] - minC[c];
                best = c;
            }
        return best;
    }
    int range() const
    {
        int r = 0;
        for (int c = 0; c < 3; ++c)
            r = std::max(r, maxC[c] - minC[c]);
        return r;
    }
};

inline void binColor(int bin, int out[3])
{
    out[0] = ((bin >> 10) & 31) << 3;
    out[1] = ((bin >> 5) & 31) << 3;
    out[2] = (bin & 31) << 3;
}

class BitWriter {
public:
    explicit BitWriter(QByteArray &out)
        : m_out(out)
    {
    }
    void write(int code, int bits)
    {
        m_acc |= std::uint32_t(code) << m_n;
        m_n += bits;
        while (m_n >= 8) {
            m_out.append(char(m_acc & 0xff));
            m_acc >>= 8;
            m_n -= 8;
        }
    }
    void flush()
    {
        if (m_n > 0)
            m_out.append(char(m_acc & 0xff));
        m_acc = 0;
        m_n = 0;
    }

private:
    QByteArray &m_out;
    std::uint32_t m_acc = 0;
    int m_n = 0;
};

void putU16(QByteArray &b, int v)
{
    b.append(char(v & 0xff));
    b.append(char((v >> 8) & 0xff));
}

} // namespace

std::vector<GifEncoder::Rgb> GifEncoder::buildPalette(const QVector<QImage> &images, int colors)
{
    colors = std::clamp(colors, 1, 256);
    std::vector<Bin> hist(kBins);
    for (const QImage &src : images) {
        if (src.isNull())
            continue;
        const QImage img = src.format() == QImage::Format_ARGB32
            ? src
            : src.convertToFormat(QImage::Format_ARGB32);
        for (int y = 0; y < img.height(); ++y) {
            const QRgb *line = reinterpret_cast<const QRgb *>(img.constScanLine(y));
            for (int x = 0; x < img.width(); ++x) {
                const QRgb c = line[x];
                if (qAlpha(c) < 128)
                    continue;
                Bin &b = hist[size_t(binOf(qRed(c), qGreen(c), qBlue(c)))];
                ++b.count;
                b.r += std::uint64_t(qRed(c));
                b.g += std::uint64_t(qGreen(c));
                b.b += std::uint64_t(qBlue(c));
            }
        }
    }

    Box first;
    for (int i = 0; i < kBins; ++i)
        if (hist[size_t(i)].count)
            first.bins.push_back(i);
    std::vector<Rgb> palette;
    if (first.bins.empty())
        return palette;

    auto fit = [&](Box &box) {
        box.total = 0;
        for (int c = 0; c < 3; ++c) {
            box.minC[c] = 255;
            box.maxC[c] = 0;
        }
        for (int bi : box.bins) {
            int col[3];
            binColor(bi, col);
            box.total += hist[size_t(bi)].count;
            for (int c = 0; c < 3; ++c) {
                box.minC[c] = std::min(box.minC[c], col[c]);
                box.maxC[c] = std::max(box.maxC[c], col[c]);
            }
        }
    };
    fit(first);
    std::vector<Box> boxes;
    boxes.push_back(std::move(first));

    while (int(boxes.size()) < colors) {
        // Split the box with the most pixels (weighted by its colour range) that can be split.
        int pick = -1;
        double bestScore = -1;
        for (size_t i = 0; i < boxes.size(); ++i) {
            if (boxes[i].bins.size() < 2)
                continue;
            const double score = double(boxes[i].total) * (boxes[i].range() + 1);
            if (score > bestScore) {
                bestScore = score;
                pick = int(i);
            }
        }
        if (pick < 0)
            break;
        Box box = std::move(boxes[size_t(pick)]);
        const int ch = box.widestChannel();
        const int shift = ch == 0 ? 10 : (ch == 1 ? 5 : 0);
        std::sort(box.bins.begin(), box.bins.end(),
            [&](int a, int b) { return ((a >> shift) & 31) < ((b >> shift) & 31); });
        // Split at the weighted median, keeping both halves non-empty.
        std::uint64_t acc = 0;
        size_t cut = 1;
        for (size_t i = 0; i < box.bins.size(); ++i) {
            acc += hist[size_t(box.bins[i])].count;
            if (acc * 2 >= box.total) {
                cut = i + 1;
                break;
            }
        }
        cut = std::clamp<size_t>(cut, 1, box.bins.size() - 1);
        Box a, b;
        a.bins.assign(box.bins.begin(), box.bins.begin() + std::ptrdiff_t(cut));
        b.bins.assign(box.bins.begin() + std::ptrdiff_t(cut), box.bins.end());
        fit(a);
        fit(b);
        boxes[size_t(pick)] = std::move(a);
        boxes.push_back(std::move(b));
    }

    for (const Box &box : boxes) {
        std::uint64_t n = 0, r = 0, g = 0, b = 0;
        for (int bi : box.bins) {
            const Bin &bin = hist[size_t(bi)];
            n += bin.count;
            r += bin.r;
            g += bin.g;
            b += bin.b;
        }
        if (!n)
            continue;
        palette.push_back({ std::uint8_t((r + n / 2) / n), std::uint8_t((g + n / 2) / n),
            std::uint8_t((b + n / 2) / n) });
    }
    return palette;
}

QByteArray GifEncoder::lzwCompress(const std::vector<std::uint8_t> &indices, int minCodeSize)
{
    QByteArray out;
    BitWriter bw(out);
    const int clearCode = 1 << minCodeSize;
    const int eoiCode = clearCode + 1;
    constexpr int kHash = 10007; // Prime, more than twice the 4096 codes
    std::vector<std::int32_t> keys(kHash, -1);
    std::vector<std::int16_t> codes(kHash, 0);

    int next = eoiCode + 1;
    int size = minCodeSize + 1;
    bw.write(clearCode, size);
    if (indices.empty()) {
        bw.write(eoiCode, size);
        bw.flush();
        return out;
    }
    int prefix = indices[0];
    for (size_t i = 1; i < indices.size(); ++i) {
        const int c = indices[i];
        const std::int32_t key = (prefix << 8) | c;
        size_t h = size_t(std::uint32_t(key) * 2654435761u) % kHash;
        int found = -1;
        while (keys[h] != -1) {
            if (keys[h] == key) {
                found = codes[h];
                break;
            }
            h = (h + 1) % kHash;
        }
        if (found >= 0) {
            prefix = found;
            continue;
        }
        bw.write(prefix, size);
        if (next == (1 << size) && size < 12)
            ++size;
        if (next < 4096) {
            keys[h] = key;
            codes[h] = std::int16_t(next);
            ++next;
        } else {
            bw.write(clearCode, size);
            std::fill(keys.begin(), keys.end(), -1);
            next = eoiCode + 1;
            size = minCodeSize + 1;
        }
        prefix = c;
    }
    bw.write(prefix, size);
    if (next == (1 << size) && size < 12)
        ++size;
    bw.write(eoiCode, size);
    bw.flush();
    return out;
}

GifEncoder::GifEncoder(QIODevice *device, const QSize &size, double fps, const Options &options)
    : m_dev(device)
    , m_size(size)
    , m_fps(fps > 0 ? fps : 24.0)
    , m_opt(options)
{
    m_opt.maxColors = std::clamp(m_opt.maxColors, 2, 256);
}

int GifEncoder::nextDelay()
{
    m_delayAcc += 100.0 / m_fps;
    int d = int(std::lround(m_delayAcc)) - m_delayEmitted;
    d = std::max(d, 2); // Viewers treat 0/1 as "slow"; 2cs (50 fps) is the practical floor
    m_delayEmitted += d;
    return d;
}

bool GifEncoder::writeHeader(const std::vector<Rgb> *globalPalette)
{
    QByteArray h("GIF89a");
    putU16(h, m_size.width());
    putU16(h, m_size.height());
    if (globalPalette) {
        int bits = 1;
        while ((1 << bits) < int(globalPalette->size()))
            ++bits;
        h.append(char(0x80 | (7 << 4) | (bits - 1)));
        h.append(char(0)); // Background index
        h.append(char(0)); // Aspect
        for (int i = 0; i < (1 << bits); ++i) {
            const Rgb c = i < int(globalPalette->size()) ? (*globalPalette)[size_t(i)] : Rgb {};
            h.append(char(c[0]));
            h.append(char(c[1]));
            h.append(char(c[2]));
        }
    } else {
        h.append(char(0x70)); // No global table
        h.append(char(0));
        h.append(char(0));
    }
    if (m_opt.loop) {
        h.append("\x21\xFF\x0B", 3);
        h.append("NETSCAPE2.0");
        h.append("\x03\x01\x00\x00\x00", 5); // Loop forever
    }
    m_headerWritten = true;
    return m_dev->write(h) == h.size();
}

bool GifEncoder::writeFrame(const QImage &frameIn, const std::vector<Rgb> &palette, bool local)
{
    const int reserved = m_opt.transparent ? 1 : 0;
    const int w = m_size.width(), h = m_size.height();
    QImage img = frameIn.convertToFormat(QImage::Format_ARGB32);
    if (img.size() != m_size)
        img = img.scaled(m_size, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);

    const int n = int(palette.size());
    const int total = n + reserved;
    int bits = 1;
    while ((1 << bits) < total)
        ++bits;
    const int minCode = std::max(2, bits);

    // Nearest-colour cache over RGB555.
    std::vector<std::int16_t> lut(kBins, -1);
    auto nearest = [&](int r, int g, int b) -> int {
        r = std::clamp(r, 0, 255);
        g = std::clamp(g, 0, 255);
        b = std::clamp(b, 0, 255);
        const int bin = binOf(r, g, b);
        std::int16_t &slot = lut[size_t(bin)];
        if (slot >= 0)
            return slot;
        const int cr = (((bin >> 10) & 31) << 3) | 4, cg = (((bin >> 5) & 31) << 3) | 4,
                  cb = ((bin & 31) << 3) | 4;
        int best = 0, bestD = 1 << 30;
        for (int i = 0; i < n; ++i) {
            const int dr = cr - palette[size_t(i)][0], dg = cg - palette[size_t(i)][1],
                      db = cb - palette[size_t(i)][2];
            const int d = 3 * dr * dr + 4 * dg * dg + 2 * db * db;
            if (d < bestD) {
                bestD = d;
                best = i;
            }
        }
        slot = std::int16_t(best);
        return best;
    };

    std::vector<std::uint8_t> idx(size_t(w) * size_t(h), 0);
    if (n > 0) {
        std::vector<float> errCur(size_t(w + 2) * 3, 0.f), errNext(size_t(w + 2) * 3, 0.f);
        for (int y = 0; y < h; ++y) {
            const QRgb *line = reinterpret_cast<const QRgb *>(img.constScanLine(y));
            std::fill(errNext.begin(), errNext.end(), 0.f);
            for (int x = 0; x < w; ++x) {
                const QRgb c = line[x];
                if (qAlpha(c) < 128 && reserved) {
                    idx[size_t(y) * size_t(w) + size_t(x)] = 0;
                    continue;
                }
                int r = qRed(c), g = qGreen(c), b = qBlue(c);
                if (m_opt.dither) {
                    const float *e = &errCur[size_t(x + 1) * 3];
                    r += int(std::lround(e[0]));
                    g += int(std::lround(e[1]));
                    b += int(std::lround(e[2]));
                }
                const int pi = nearest(r, g, b);
                idx[size_t(y) * size_t(w) + size_t(x)] = std::uint8_t(pi + reserved);
                if (m_opt.dither) {
                    const float ev[3] = { float(std::clamp(r, 0, 255) - palette[size_t(pi)][0]),
                        float(std::clamp(g, 0, 255) - palette[size_t(pi)][1]),
                        float(std::clamp(b, 0, 255) - palette[size_t(pi)][2]) };
                    for (int k = 0; k < 3; ++k) {
                        errCur[size_t(x + 2) * 3 + size_t(k)] += ev[k] * 7.f / 16.f;
                        errNext[size_t(x) * 3 + size_t(k)] += ev[k] * 3.f / 16.f;
                        errNext[size_t(x + 1) * 3 + size_t(k)] += ev[k] * 5.f / 16.f;
                        errNext[size_t(x + 2) * 3 + size_t(k)] += ev[k] * 1.f / 16.f;
                    }
                }
            }
            std::swap(errCur, errNext);
        }
    }

    QByteArray b;
    // Graphic control extension.
    b.append("\x21\xF9\x04", 3);
    const int disposal = reserved ? 2 : 1; // Restore to background so transparency shows through
    b.append(char((disposal << 2) | (reserved ? 1 : 0)));
    putU16(b, nextDelay());
    b.append(char(0)); // Transparent index
    b.append(char(0));
    // Image descriptor.
    b.append(char(0x2C));
    putU16(b, 0);
    putU16(b, 0);
    putU16(b, w);
    putU16(b, h);
    if (local) {
        b.append(char(0x80 | (bits - 1)));
        for (int i = 0; i < (1 << bits); ++i) {
            Rgb c {};
            if (i >= reserved && i - reserved < n)
                c = palette[size_t(i - reserved)];
            b.append(char(c[0]));
            b.append(char(c[1]));
            b.append(char(c[2]));
        }
    } else {
        b.append(char(0));
    }
    b.append(char(minCode));
    const QByteArray lzw = lzwCompress(idx, minCode);
    for (int pos = 0; pos < lzw.size(); pos += 255) {
        const int len = std::min(255, int(lzw.size()) - pos);
        b.append(char(len));
        b.append(lzw.constData() + pos, len);
    }
    b.append(char(0));
    return m_dev->write(b) == b.size();
}

bool GifEncoder::addFrame(const QImage &frame)
{
    if (m_finished || frame.isNull() || !m_dev)
        return false;
    ++m_frames;
    if (m_opt.globalPalette) {
        m_pending.push_back(frame.size() == m_size
                ? frame
                : frame.scaled(m_size, Qt::IgnoreAspectRatio, Qt::SmoothTransformation));
        return true;
    }
    if (!m_headerWritten && !writeHeader(nullptr)) {
        m_error = QObject::tr("Could not write the GIF file.");
        return false;
    }
    const std::vector<Rgb> pal
        = buildPalette({ frame }, m_opt.maxColors - (m_opt.transparent ? 1 : 0));
    if (!writeFrame(frame, pal, true)) {
        m_error = QObject::tr("Could not write the GIF file.");
        return false;
    }
    return true;
}

bool GifEncoder::finish()
{
    if (m_finished)
        return m_error.isEmpty();
    m_finished = true;
    if (m_opt.globalPalette && !m_pending.isEmpty()) {
        const int reserved = m_opt.transparent ? 1 : 0;
        const std::vector<Rgb> pal = buildPalette(m_pending, m_opt.maxColors - reserved);
        std::vector<Rgb> table;
        if (reserved)
            table.push_back({ 0, 0, 0 });
        table.insert(table.end(), pal.begin(), pal.end());
        if (!writeHeader(&table)) {
            m_error = QObject::tr("Could not write the GIF file.");
            return false;
        }
        for (const QImage &f : std::as_const(m_pending))
            if (!writeFrame(f, pal, false)) {
                m_error = QObject::tr("Could not write the GIF file.");
                return false;
            }
        m_pending.clear();
    }
    if (!m_headerWritten && !writeHeader(nullptr))
        return false;
    const char trailer = 0x3B;
    if (m_dev->write(&trailer, 1) != 1) {
        m_error = QObject::tr("Could not write the GIF file.");
        return false;
    }
    return true;
}

} // namespace wp::io
