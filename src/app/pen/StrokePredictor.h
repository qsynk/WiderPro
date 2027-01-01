#pragma once

// Where the pen is going to be a few milliseconds from now, guessed from where
// it has just been. The canvas draws that far ahead of the real line, so that
// the ink seems to stay under the tip; the guess is only ever shown, never put
// into the drawing.

#include <QPointF>
#include <QVector>

namespace wp {

class StrokePredictor {
public:
    // `aheadMs` 0 turns the guess off.
    void begin(int aheadMs);
    // A real sample, in view coordinates, with the pen's own time.
    void add(const QPointF &pos, qint64 timeMs);
    void clear() { m_samples.clear(); }
    int aheadMs() const { return m_ahead; }

    // The points after the newest sample, nearest first; empty when there is
    // nothing to guess (the pen rests, turns sharply or has just landed).
    QVector<QPointF> guess() const;

    // Never further than this from the pen (view pixels).
    static constexpr double kReach = 48;

private:
    struct Sample {
        QPointF pos;
        qint64 ms;
    };
    QVector<Sample> m_samples; // The last few, oldest first
    int m_ahead = 0;
};

} // namespace wp
