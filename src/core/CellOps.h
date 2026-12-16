#pragma once

#include <QString>
#include <QVector>

#include <functional>

namespace wp {

// Pure operations on an exposure (one layer's cells) used by the Xsheet cell
// operations (G126), the fill handle and the ripple edge drag (G187). They
// never touch a Document; Document wraps them in undo steps.
enum class CellOp {
    Reverse, // Mirror the order of the cells in the range
    Random, // Shuffle the cells in the range (seeded, reproducible)
    Autoexpose, // Hold each drawing over the empty cells up to the next drawing
    RollUp, // Rotate: every cell moves one frame earlier, the first goes last
    RollDown, // Rotate: every cell moves one frame later, the last goes first
    Each, // Keep every Nth cell of the range, later cells move up
    ResetStep, // Collapse holds to single cells (back to 1s), later cells move up
};

struct CellOpParams {
    int n = 2; // Each: keep every n-th cell
    quint32 seed = 1; // Random
};

// Applies `op` to cells [from, to] of `exposure` and returns the new exposure
// (same length). Out-of-range bounds are clamped; an empty range returns the
// input unchanged.
QVector<QString> applyCellOp(const QVector<QString> &exposure, int from, int to, CellOp op,
    const CellOpParams &params = {});

// Fill handle: extends (or shrinks) the pattern of cells [from, to] to `newTo`.
// Growing repeats the pattern; when the cells are a run of consecutive numbers
// (1 2 3) and `hasDrawing` accepts the next number, the numbers continue
// instead (4 5 6). Shrinking clears the cells after newTo up to `to`.
QVector<QString> fillCellPattern(const QVector<QString> &exposure, int from, int to, int newTo,
    const std::function<bool(const QString &)> &hasDrawing = {});

// Ripple edit of the hold containing `frame`: its last cell moves to `newEnd`
// (>= the hold's first cell). Longer: copies of the drawing are inserted and
// later cells move down; shorter: cells are removed and later cells move up.
// The result may be longer than the input by the amount inserted (the caller
// trims or grows the scene).
QVector<QString> rippleHold(const QVector<QString> &exposure, int frame, int newEnd);

} // namespace wp
