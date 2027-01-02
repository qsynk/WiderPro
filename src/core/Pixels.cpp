#include "core/Pixels.h"

#include "widerpro_rs.h"

#include <QColorSpace>
#include <QMutex>

#include <cstdlib>
#include <utility>

namespace wp {

namespace {
std::atomic<quint32> clockTicks { 1 };
std::atomic<bool> unpackingFails { false };
} // namespace

struct PackedPixels::Data {
    std::unique_ptr<WpPixels, decltype(&wp_pixels_free)> pixels { nullptr, wp_pixels_free };
    QSize size;
    QImage::Format format = QImage::Format_Invalid;
    qreal ratio = 1;
    int dotsX = 0, dotsY = 0;
    QColorSpace colours;
    qint64 key = 0, source = 0;
    // Guards `live` and the filling of any Pixels that holds this.
    mutable QMutex mutex;
    QImage live;

    // The caller holds the mutex.
    const QImage &unpacked()
    {
        if (!live.isNull() || unpackingFails.load(std::memory_order_relaxed))
            return live;
        // Memory that comes zeroed: what was clear is not even touched.
        auto *memory = static_cast<uchar *>(std::calloc(size_t(size.width()) * size_t(size.height()), 4));
        if (!memory)
            return live;
        if (!wp_pixels_restore(pixels.get(), reinterpret_cast<uint32_t *>(memory), size.width())) {
            std::free(memory);
            return live;
        }
        QImage image(memory, size.width(), size.height(), qsizetype(size.width()) * 4, format,
            [](void *held) { std::free(held); }, memory);
        if (image.isNull()) {
            std::free(memory);
            return live;
        }
        // Nobody else has it yet, so none of these copies the pixels.
        image.setDevicePixelRatio(ratio);
        image.setDotsPerMeterX(dotsX);
        image.setDotsPerMeterY(dotsY);
        if (colours.isValid())
            image.setColorSpace(colours);
        live = std::move(image);
        return live;
    }
};

PackedPixels::PackedPixels(std::unique_ptr<Data> data)
    : d(std::move(data))
{
}

PackedPixels::~PackedPixels() = default;

qint64 PackedPixels::bytes() const
{
    return qint64(wp_pixels_bytes(d->pixels.get()));
}

QSize PackedPixels::size() const
{
    return d->size;
}

qint64 PackedPixels::source() const
{
    return d->source;
}

bool PackedPixels::prepare()
{
    const QMutexLocker lock(&d->mutex);
    return !d->unpacked().isNull();
}

void PackedPixels::letGo()
{
    const QMutexLocker lock(&d->mutex);
    d->live = QImage();
}

Pixels::Pixels(QImage image)
    : m_image(std::move(image))
{
}

Pixels::Pixels(const Pixels &other)
{
    *this = other;
}

Pixels &Pixels::operator=(const Pixels &other)
{
    if (this == &other)
        return *this;
    const auto take = [&](bool hot) {
        m_image = other.m_image;
        m_seen = other.m_seen;
        m_packed = other.m_packed;
        m_key = other.m_key;
        m_hot.store(hot, std::memory_order_release);
        m_used.store(other.lastUsed(), std::memory_order_relaxed);
    };
    if (other.m_hot.load(std::memory_order_acquire)) {
        take(true);
    } else {
        // Another thread may be unpacking it this moment.
        const PackedPtr shared = other.m_packed;
        const QMutexLocker lock(&shared->d->mutex);
        take(other.m_hot.load(std::memory_order_acquire));
    }
    return *this;
}

Pixels::Pixels(Pixels &&other) noexcept
{
    *this = std::move(other);
}

Pixels &Pixels::operator=(Pixels &&other) noexcept
{
    if (this == &other)
        return *this;
    m_image = std::move(other.m_image);
    m_packed = std::move(other.m_packed);
    m_seen = other.m_seen;
    m_key = other.m_key;
    m_hot.store(other.m_hot.load(std::memory_order_acquire), std::memory_order_release);
    m_used.store(other.lastUsed(), std::memory_order_relaxed);
    other.set(QImage());
    return *this;
}

bool Pixels::load() const
{
    if (m_hot.load(std::memory_order_acquire))
        return true;
    const QMutexLocker lock(&m_packed->d->mutex);
    if (m_hot.load(std::memory_order_acquire))
        return true;
    const QImage &unpacked = m_packed->d->unpacked();
    if (unpacked.isNull())
        return false;
    m_image = unpacked;
    m_seen = unpacked.cacheKey();
    m_hot.store(true, std::memory_order_release);
    return true;
}

const QImage &Pixels::image() const
{
    m_used.store(now(), std::memory_order_relaxed);
    load(); // Failed: m_image is null
    return m_image;
}

QImage &Pixels::edit()
{
    m_used.store(now(), std::memory_order_relaxed);
    if (!load()) {
        thread_local QImage nobodys;
        nobodys = QImage();
        return nobodys;
    }
    // Packed again from scratch. key() stays until the pixels change.
    m_packed.reset();
    return m_image;
}

void Pixels::set(QImage image)
{
    m_image = std::move(image);
    m_packed.reset();
    m_seen = 0;
    m_key = 0;
    m_hot.store(true, std::memory_order_release);
    m_used.store(now(), std::memory_order_relaxed);
}

QImage Pixels::peek() const
{
    if (m_hot.load(std::memory_order_acquire))
        return m_image;
    const QMutexLocker lock(&m_packed->d->mutex);
    if (m_hot.load(std::memory_order_acquire))
        return m_image;
    const bool held = !m_packed->d->live.isNull();
    const QImage out = m_packed->d->unpacked();
    if (!held)
        m_packed->d->live = QImage();
    return out;
}

bool Pixels::isNull() const
{
    return m_hot.load(std::memory_order_acquire) && m_image.isNull();
}

QSize Pixels::size() const
{
    return m_hot.load(std::memory_order_acquire) ? m_image.size() : m_packed->d->size;
}

qint64 Pixels::key() const
{
    if (m_hot.load(std::memory_order_acquire) && m_image.cacheKey() != m_seen)
        return m_image.cacheKey();
    return m_key;
}

PackedPtr Pixels::pack(const QImage &image, qint64 key)
{
    if (image.isNull() || image.depth() != 32 || image.bytesPerLine() % 4 || !image.textKeys().isEmpty())
        return {};
    auto data = std::make_unique<PackedPixels::Data>();
    data->pixels.reset(wp_pixels_new(reinterpret_cast<const uint32_t *>(image.constBits()),
        int(image.bytesPerLine() / 4), image.width(), image.height()));
    if (!data->pixels || wp_pixels_bytes(data->pixels.get()) > uint64_t(image.sizeInBytes()) * 3 / 4)
        return {};
    data->size = image.size();
    data->format = image.format();
    data->ratio = image.devicePixelRatio();
    data->dotsX = image.dotsPerMeterX();
    data->dotsY = image.dotsPerMeterY();
    data->colours = image.colorSpace();
    data->key = key;
    data->source = image.cacheKey();
    return PackedPtr(new PackedPixels(std::move(data)));
}

bool Pixels::adopt(const PackedPtr &packed)
{
    if (!packed || !m_hot.load(std::memory_order_acquire) || m_image.isNull()
        || m_image.cacheKey() != packed->d->source)
        return false;
    m_packed = packed;
    m_key = packed->d->key;
    m_seen = packed->d->source;
    m_hot.store(false, std::memory_order_release);
    m_image = QImage();
    return true;
}

bool Pixels::release()
{
    if (!m_packed || !m_hot.load(std::memory_order_acquire) || m_image.cacheKey() != m_seen)
        return false;
    m_hot.store(false, std::memory_order_release);
    m_image = QImage();
    m_packed->letGo();
    return true;
}

void Pixels::tick()
{
    clockTicks.fetch_add(1, std::memory_order_relaxed);
}

quint32 Pixels::now()
{
    return clockTicks.load(std::memory_order_relaxed);
}

void Pixels::failUnpacking(bool fail)
{
    unpackingFails = fail;
}

} // namespace wp
