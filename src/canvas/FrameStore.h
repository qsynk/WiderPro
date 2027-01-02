#pragma once

#include <QByteArray>
#include <QHash>
#include <QImage>
#include <QList>

namespace wp {

// Finished pictures of frames, packed. Drawings are mostly flat colour and
// repeated lines, so a frame takes a small part of its size and unpacks in a
// few milliseconds: many more fit in the same memory. Nothing is lost.
class FrameStore {
public:
    struct Packed {
        QByteArray data;
        QSize size;
        double dpr = 1;
        bool isNull() const { return data.isEmpty(); }
    };
    static Packed pack(const QImage &image); // 32 bits a pixel
    static QImage unpack(const Packed &packed);

    explicit FrameStore(qsizetype budget = 0) : m_budget(budget) { }
    void setBudget(qsizetype bytes) { m_budget = bytes; }
    qsizetype budget() const { return m_budget; }
    qsizetype bytes() const { return m_bytes; }

    bool contains(int frame) const { return m_frames.contains(frame); }
    bool isEmpty() const { return m_frames.isEmpty(); }
    QList<int> frames() const { return m_frames.keys(); }
    int lastUsed() const { return m_order.isEmpty() ? -1 : m_order.last(); }
    // Null when not held. Counts as a use.
    QImage picture(int frame);
    QSize sizeOf(int frame) const { return m_frames.value(frame).size; }
    double dprOf(int frame) const { return m_frames.value(frame).dpr; }

    // Keeps the frame and drops others until all fit: those used longest ago
    // or, while playing, those that will be needed last (`playhead` >= 0, with
    // `count` frames in the loop). False when it was not kept.
    bool put(int frame, Packed packed, int playhead = -1, int count = 0);
    void clear();

private:
    void drop(int frame);

    QHash<int, Packed> m_frames;
    QList<int> m_order; // Oldest use first
    qsizetype m_bytes = 0;
    qsizetype m_budget = 0;
};

} // namespace wp
