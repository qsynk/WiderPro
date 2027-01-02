#pragma once

#include <QImage>

#include <atomic>
#include <memory>

namespace wp {

// A picture packed without loss (rust/crates/wp-project, pixels). All who
// share it get the same unpacked picture. Safe to use from any thread.
class PackedPixels;
using PackedPtr = std::shared_ptr<PackedPixels>;

// The pixels of a painted picture. They are reached only through image() to
// read and edit() to write, so that a picture nobody looks at can be kept
// packed without any part of the program reading an empty one by mistake.
//
// Copies share the data until one of them is edited, as QImage does. image()
// of one Pixels may be called from several threads at once; everything that
// changes it (edit, set, adopt, release) belongs to the thread that owns it,
// and never happens to a copy of another thread. So a reference from image()
// lasts until its owner changes the picture, as a QImage would.
class Pixels {
public:
    Pixels() = default;
    Pixels(QImage image); // Implicit: BitmapCanvas { image, origin, scale }
    Pixels(const Pixels &other);
    Pixels(Pixels &&other) noexcept;
    Pixels &operator=(const Pixels &other);
    Pixels &operator=(Pixels &&other) noexcept;
    ~Pixels() = default;

    // Unpacks if need be. Null when there is no picture, and when memory ran
    // out: the packed form then stays, and load() says false.
    const QImage &image() const;
    // The picture to write into. When memory ran out, a null picture that is
    // nobody's: what is drawn there is lost, the packed picture is not.
    QImage &edit();
    void set(QImage image);
    // The picture for this caller only: nothing is kept here that was packed.
    QImage peek() const;
    bool load() const; // False: still packed, as memory ran out

    // These never unpack.
    bool isNull() const;
    QSize size() const;
    // Changes whenever the pixels do, and is never used again for others.
    // Packing and unpacking leave it as it was.
    qint64 key() const;

    // ---- for the one who keeps memory small (render/PixelKeeper) ----------

    bool isPacked() const { return !m_hot.load(std::memory_order_acquire); }
    // The unpacked picture held here (null when packed), without counting as a
    // look at it.
    QImage held() const { return isPacked() ? QImage() : m_image; }
    // The packed form, if there is one.
    const PackedPtr &packed() const { return m_packed; }
    // Packs `image`; null when that gains nothing or memory ran out. `key` is
    // what key() of its holder says. Any thread.
    static PackedPtr pack(const QImage &image, qint64 key);
    // Lets the picture go for `packed`, if it was made of it.
    bool adopt(const PackedPtr &packed);
    // Lets the picture go when the packed form of it is still here.
    bool release();
    // When image() or edit() was last called, in ticks of the clock.
    quint32 lastUsed() const { return m_used.load(std::memory_order_relaxed); }
    static void tick();
    static quint32 now();

    // For tests: while true, no picture can be unpacked.
    static void failUnpacking(bool fail);

private:
    mutable QImage m_image;
    PackedPtr m_packed;
    // False: m_image is empty and the picture is in m_packed.
    mutable std::atomic<bool> m_hot { true };
    mutable qint64 m_seen = 0; // cacheKey() of m_image while it is the packed picture
    qint64 m_key = 0; // What key() says for it
    mutable std::atomic<quint32> m_used { 0 };
};

class PackedPixels {
public:
    ~PackedPixels();
    PackedPixels(const PackedPixels &) = delete;
    PackedPixels &operator=(const PackedPixels &) = delete;

    qint64 bytes() const; // Memory of the packed form
    QSize size() const;
    qint64 source() const; // cacheKey() of the picture it was made of
    // Unpacks now and holds the result for those who ask; false: no memory.
    bool prepare();
    // Lets go of the picture held for sharers; those who have it keep it.
    void letGo();

private:
    friend class Pixels;
    struct Data;
    explicit PackedPixels(std::unique_ptr<Data> data);
    std::unique_ptr<Data> d;
};

} // namespace wp
