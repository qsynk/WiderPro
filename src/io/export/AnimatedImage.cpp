#include "AnimatedImage.h"

#include "io/package/ZipFile.h"

#include <QBuffer>
#ifdef WP_BUNDLED_WEBP
#include <webp/encode.h>
#else
#include <QLibrary>
#endif
#include <QtEndian>

#include <cmath>
#include <memory>
#include <numeric>

namespace wp::io {
namespace {
    // The standalone lossless encoder has a stable C ABI. Keeping it optional
    // lets APNG and the rest of Export work without any WebP installation.
    struct WebP {
        using Encode = size_t (*)(const uchar *, int, int, int, uchar **);
        using Free = void (*)(void *);
#ifdef WP_BUNDLED_WEBP
        Encode encode = &WebPEncodeLosslessRGBA;
        Free release = &WebPFree;
#else
        QLibrary library;
        Encode encode = nullptr;
        Free release = nullptr;
        WebP()
        {
            for (const auto &name : { "webp", "libwebp", "libwebp-7" }) {
                library.setFileNameAndVersion(QString::fromLatin1(name), 7);
                if (!library.load()) {
                    library.setFileName(QString::fromLatin1(name));
                    if (!library.load())
                        continue;
                }
                encode = reinterpret_cast<Encode>(library.resolve("WebPEncodeLosslessRGBA"));
                release = reinterpret_cast<Free>(library.resolve("WebPFree"));
                if (encode && release)
                    return;
                library.unload();
            }
        }
#endif
    };
    const WebP &codec()
    {
        static const WebP api;
        return api;
    }
    QByteArray be(quint32 n, int bytes = 4)
    {
        n = qToBigEndian(n);
        return QByteArray(reinterpret_cast<const char *>(&n) + 4 - bytes, bytes);
    }
    QByteArray le(quint32 n, int bytes = 4)
    {
        n = qToLittleEndian(n);
        return QByteArray(reinterpret_cast<const char *>(&n), bytes);
    }
}
bool animatedWebpAvailable()
{
    return codec().encode && codec().release;
}
AnimatedImage::AnimatedImage(
    QSaveFile &file, bool webp, QSize size, double fps, int count, bool loop)
    : m_file(file)
    , m_webp(webp)
    , m_size(size)
    , m_fps(fps)
    , m_count(count)
    , m_loop(loop)
{
}
bool AnimatedImage::put(const QByteArray &bytes)
{
    return m_file.write(bytes) == bytes.size();
}
bool AnimatedImage::chunk(const QByteArray &tag, const QByteArray &data)
{
    return put(be(data.size())) && put(tag) && put(data) && put(be(crc32Of(data, crc32Of(tag))));
}
bool AnimatedImage::add(const QImage &frame)
{
    if (m_index >= m_count || frame.isNull() || frame.size() != m_size)
        return false;
    const auto rgba = frame.convertToFormat(QImage::Format_RGBA8888);
    if (rgba.isNull() || !(m_webp ? webpFrame(rgba) : pngFrame(rgba)))
        return false;
    ++m_index;
    return true;
}
bool AnimatedImage::pngFrame(const QImage &rgba)
{
    // Let Qt compress a single RGBA PNG. Reuse its IDAT stream, replacing
    // the container with APNG control chunks and sequential frame numbers.
    QBuffer png;
    if (!png.open(QIODevice::WriteOnly) || !rgba.save(&png, "PNG"))
        return false;
    const auto &bytes = png.data();
    if (bytes.size() < 33 || bytes[24] != 8 || bytes[25] != 6)
        return false;
    if (!m_index && (!put(bytes.left(33)) || !chunk("acTL", be(m_count) + be(m_loop ? 0 : 1))))
        return false;
    const auto tick = [&](int i) { return qRound64(i * 60000. / m_fps); };
    int numerator = int(tick(m_index + 1) - tick(m_index)), denominator = 60000;
    const int divisor = std::gcd(numerator, denominator);
    const auto control = be(m_sequence++) + be(m_size.width()) + be(m_size.height())
        + QByteArray(8, 0) + be(numerator / divisor, 2) + be(denominator / divisor, 2)
        + QByteArray(2, 0); // No disposal, SOURCE blend.
    if (!chunk("fcTL", control))
        return false;
    bool wrote = false;
    for (qsizetype offset = 33; offset + 12 <= bytes.size();) {
        const qsizetype length = qFromBigEndian<quint32>(bytes.constData() + offset);
        if (length > bytes.size() - offset - 12)
            return false;
        if (bytes.mid(offset + 4, 4) == "IDAT") {
            auto data = bytes.mid(offset + 8, length);
            if (m_index)
                data.prepend(be(m_sequence++));
            if (!chunk(m_index ? "fdAT" : "IDAT", data))
                return false;
            wrote = true;
        }
        offset += 12 + length;
    }
    return wrote;
}
bool writeStillWebp(QIODevice &file, const QImage &image)
{
    if (!animatedWebpAvailable())
        return false;
    const QImage rgba = image.convertToFormat(QImage::Format_RGBA8888);
    if (rgba.isNull())
        return false;
    uchar *raw = nullptr;
    const size_t size = codec().encode(
        rgba.constBits(), rgba.width(), rgba.height(), int(rgba.bytesPerLine()), &raw);
    std::unique_ptr<uchar, WebP::Free> buffer(raw, codec().release);
    return raw && size && file.write(reinterpret_cast<const char *>(raw), qint64(size)) == qint64(size);
}

bool AnimatedImage::webpFrame(const QImage &rgba)
{
    if (!animatedWebpAvailable())
        return false;
    if (!m_index) {
        const auto header = QByteArray("RIFF") + le(0) + "WEBPVP8X" + le(10) + le(0x12)
            + le(m_size.width() - 1, 3) + le(m_size.height() - 1, 3) + "ANIM" + le(6) + le(0)
            + le(m_loop ? 0 : 1, 2);
        if (!put(header))
            return false;
    }
    uchar *raw = nullptr;
    const size_t size = codec().encode(
        rgba.constBits(), rgba.width(), rgba.height(), int(rgba.bytesPerLine()), &raw);
    std::unique_ptr<uchar, WebP::Free> buffer(raw, codec().release);
    if (!raw || size < 20 || size > 0xffffff00u
        || QByteArrayView(reinterpret_cast<const char *>(raw + 12), 4) != "VP8L")
        return false;
    // Distribute fractional milliseconds across frame boundaries to avoid drift.
    const auto tick = [&](int i) { return qRound64(i * 1000. / m_fps); };
    const int delay = int(tick(m_index + 1) - tick(m_index));
    const auto header = QByteArray("ANMF") + le(size - 12 + 16) + QByteArray(6, 0)
        + le(m_size.width() - 1, 3) + le(m_size.height() - 1, 3) + le(delay, 3) + char(2);
    const qint64 bytes = qint64(size) - 12;
    return m_file.pos() + header.size() + bytes <= 0xfffffff6LL && put(header)
        && m_file.write(reinterpret_cast<const char *>(raw + 12), bytes) == bytes;
}
bool AnimatedImage::finish()
{
    if (!m_index || m_index != m_count)
        return false;
    if (!m_webp)
        return chunk("IEND", { });
    const qint64 end = m_file.pos();
    return m_file.seek(4) && put(le(end - 8)) && m_file.seek(end);
}
}
