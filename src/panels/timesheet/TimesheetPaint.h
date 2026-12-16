#pragma once

#include "core/Layer.h"
#include "core/Timesheet.h"

#include <QColor>
#include <QPainter>
#include <QRect>

#include <functional>

namespace wp {

// Colours used to draw the sheet (theme colours on screen, ink on paper for the PDF).
struct SheetColors {
    QColor paper;
    QColor paperAlt;
    QColor text;
    QColor dim;
    QColor grid; // Thin row lines
    QColor rule; // Medium rule (every 6 frames)
    QColor heavy; // Heavy rule (every second)
    QColor hold; // Hold lines
    QColor key;
    QColor breakdown;
    QColor inbetween;
    QColor accent;
    QColor dialogueFill;
};

// Width reserved at the right of a cel column for the in-between chart ladder and the notes.
constexpr int kCelChartWidth = 20;
constexpr int kCelNoteWidth = 30;

// Draws one cel cell: drawing name at the start of a hold, a vertical line through held frames,
// "x" for an empty cell right after a drawing, mouth shape / notes at the right.
void paintCelCell(QPainter &p, const Layer &layer, int frame, const QRect &cell,
    const SheetColors &colors, bool dimmed);

// Draws the in-between chart ladder of `chart` in the column strip `strip` (x range); rows come
// from `rowRect(frame)`.
void paintChart(QPainter &p, const Layer &layer, const InbetweenChart &chart, int stripX,
    const std::function<QRect(int)> &rowRect, const SheetColors &colors, bool dimmed,
    double scale = 1.0);

// Draws the part of a dialogue entry in frames [from, to] (a visible segment) in column
// [x, x + w): speaker on the entry's first row, text one character per frame below it.
void paintDialogue(QPainter &p, const DialogueEntry &entry, int from, int to, int x, int w,
    const std::function<QRect(int)> &rowRect, const SheetColors &colors);

// "1+00": seconds + frames, frames zero padded.
QString secondsFramesLabel(int frame, int fps);

} // namespace wp
