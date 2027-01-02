#pragma once

#include <QImage>

#include <utility>

namespace wp {

// The pixels of a painted picture. They are reached only through image() to
// read and edit() to write, so that how they are held can change in one place.
// Copies share the data until one of them is edited, as QImage does.
class Pixels {
public:
    Pixels() = default;
    Pixels(QImage image) // Implicit: BitmapCanvas { image, origin, scale }
        : m_image(std::move(image))
    {
    }
    const QImage &image() const { return m_image; }
    QImage &edit() { return m_image; }
    void set(QImage image) { m_image = std::move(image); }

    bool isNull() const { return m_image.isNull(); }
    QSize size() const { return m_image.size(); }
    // Changes whenever the pixels do, and is never used again for others.
    qint64 key() const { return m_image.cacheKey(); }

private:
    QImage m_image;
};

} // namespace wp
