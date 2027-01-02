#include "canvas/FrameStore.h"

#include <algorithm>
#include <cstring>
#include <vector>

namespace wp {

namespace {
    // A word says what follows: pixels as they are, one pixel many times, or
    // the line above again so many lines.
    constexpr quint32 kAsIs = 0u << 30, kRun = 1u << 30, kSameLines = 2u << 30;
    constexpr quint32 kCount = (1u << 30) - 1;
} // namespace

FrameStore::Packed FrameStore::pack(const QImage &image)
{
    if (image.isNull() || image.depth() != 32)
        return {};
    const int w = image.width(), h = image.height();
    std::vector<quint32> out;
    out.reserve(size_t(h) * 16);
    for (int y = 0; y < h;) {
        const auto *line = reinterpret_cast<const quint32 *>(image.constScanLine(y));
        if (y > 0) {
            int same = 0;
            while (y + same < h && std::memcmp(image.constScanLine(y + same), image.constScanLine(y - 1), size_t(w) * 4) == 0)
                ++same;
            if (same) {
                out.push_back(kSameLines | quint32(same));
                y += same;
                continue;
            }
        }
        int plain = 0; // Where the pixels not yet written start
        for (int x = 0; x < w;) {
            int end = x + 1;
            while (end < w && line[end] == line[x])
                ++end;
            if (end - x >= 3) {
                if (x > plain) {
                    out.push_back(kAsIs | quint32(x - plain));
                    out.insert(out.end(), line + plain, line + x);
                }
                out.push_back(kRun | quint32(end - x));
                out.push_back(line[x]);
                plain = end;
            }
            x = end;
        }
        if (w > plain) {
            out.push_back(kAsIs | quint32(w - plain));
            out.insert(out.end(), line + plain, line + w);
        }
        ++y;
    }
    return { QByteArray(reinterpret_cast<const char *>(out.data()), qsizetype(out.size() * 4)), image.size(),
        image.devicePixelRatio() };
}

QImage FrameStore::unpack(const Packed &packed)
{
    if (packed.isNull())
        return {};
    QImage image(packed.size, QImage::Format_ARGB32_Premultiplied);
    if (image.isNull())
        return {};
    image.setDevicePixelRatio(packed.dpr);
    const auto *in = reinterpret_cast<const quint32 *>(packed.data.constData());
    const auto *end = in + packed.data.size() / 4;
    const int w = image.width(), h = image.height();
    int y = 0, x = 0;
    while (in < end && y < h) {
        const quint32 word = *in++;
        const int n = int(word & kCount);
        auto *line = reinterpret_cast<quint32 *>(image.scanLine(y));
        if ((word & ~kCount) == kSameLines) {
            for (int i = 0; i < n && y < h; ++i, ++y)
                std::memcpy(image.scanLine(y), image.constScanLine(y - 1), size_t(w) * 4);
            continue;
        }
        if ((word & ~kCount) == kRun) {
            std::fill_n(line + x, n, *in++);
        } else {
            std::memcpy(line + x, in, size_t(n) * 4);
            in += n;
        }
        x += n;
        if (x >= w) {
            x = 0;
            ++y;
        }
    }
    return image;
}

QImage FrameStore::picture(int frame)
{
    const auto it = m_frames.constFind(frame);
    if (it == m_frames.cend())
        return {};
    if (m_order.last() != frame) {
        m_order.removeOne(frame);
        m_order.append(frame);
    }
    return unpack(*it);
}

void FrameStore::drop(int frame)
{
    m_bytes -= m_frames.value(frame).data.size();
    m_frames.remove(frame);
    m_order.removeOne(frame);
}

bool FrameStore::put(int frame, Packed packed, int playhead, int count)
{
    if (m_frames.contains(frame))
        drop(frame);
    if (packed.isNull() || packed.data.size() > m_budget)
        return false;
    // How long until the playhead comes to a frame.
    const auto wait = [&](int f) { return count > 0 ? ((f - playhead) % count + count) % count : 0; };
    while (m_bytes + packed.data.size() > m_budget && !m_order.isEmpty()) {
        int victim = m_order.first();
        if (playhead >= 0 && count > 0) {
            for (int f : std::as_const(m_order))
                if (wait(f) > wait(victim))
                    victim = f;
            if (wait(victim) < wait(frame))
                return false; // All that is held is needed sooner
        }
        drop(victim);
    }
    m_bytes += packed.data.size();
    m_frames.insert(frame, std::move(packed));
    m_order.append(frame);
    return true;
}

void FrameStore::clear()
{
    m_frames.clear();
    m_order.clear();
    m_bytes = 0;
}

} // namespace wp
