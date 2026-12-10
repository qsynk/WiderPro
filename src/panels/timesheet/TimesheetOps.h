#pragma once

#include "core/Types.h"

#include <QString>
#include <QStringList>
#include <QVector>

#include <algorithm>

namespace wp {

class Document;
class Layer;

// Pure layout maths of the paper-style timesheet (no widgets, testable).
struct SheetGeometry {
    int framesPerSheet = 144;
    int fps = 24;
    int rowHeight = 20;
    int sheetHeaderHeight = 22;
    int columnHeaderHeight = 44;

    int sheetOf(int frame) const { return frame / std::max(1, framesPerSheet); }
    int rowInSheet(int frame) const { return frame % std::max(1, framesPerSheet); }
    int sheetCount(int frames) const
    {
        return std::max(1, (frames + framesPerSheet - 1) / std::max(1, framesPerSheet));
    }
    int sheetHeight() const { return sheetHeaderHeight + framesPerSheet * rowHeight; }
    // Top of a frame's row, in content coordinates (below the sticky column header).
    int rowTop(int frame) const
    {
        return sheetOf(frame) * sheetHeight() + sheetHeaderHeight + rowInSheet(frame) * rowHeight;
    }
    int contentHeight(int frames) const
    {
        const int last = std::max(0, frames - 1);
        return rowTop(last) + rowHeight + 8;
    }
    // Frame at content y; -1 inside a sheet header, -2 below the last frame.
    int frameAtY(int y, int frames) const;

    // 0 = none, 1 = medium rule (every 6 frames), 2 = heavy rule (every second).
    // The rule is drawn on the top edge of the frame.
    int ruleAt(int frame) const
    {
        if (frame % std::max(1, fps) == 0)
            return 2;
        if (frame % 6 == 0)
            return 1;
        return 0;
    }
    bool isSecondStart(int frame) const { return frame % std::max(1, fps) == 0; }
};

// Spacing styles of an in-between chart.
enum class ChartSpacing { Even, EaseIn, EaseOut, Custom };
// Positions (0..1) of `count` in-betweens between two keys.
QVector<double> chartTicks(int count, ChartSpacing spacing, const QVector<double> &custom = {});
// Parses "0.25, 0.5 0.8" style text into 0..1 ticks (invalid entries dropped, sorted).
QVector<double> parseTicks(const QString &text);

// Mouth shapes: closed / half / open, and the A-G + X chart.
QStringList mouthShapes();

namespace timesheet {

enum class NoteColumn { Camera, Memo };

bool validDrawingName(const QString &name);

// Exposes `name` on a drawing layer over [from, to], creating the drawing when it does not exist.
// One undo step. Returns false when the layer cannot be edited.
bool exposeNamed(Document *doc, Uid layer, int from, int to, const QString &name);

// Typing entry: exposes `name` from `frame` for `step` frames (clipped to the scene) and returns
// the frame the cursor should move to (or -1 when nothing was done).
int enterDrawing(Document *doc, Uid layer, int frame, const QString &name, int step);

// Sets (or, with empty text, clears) the mouth shape/note over [from, to].
void setCellNotes(Document *doc, Uid layer, int from, int to, const QString &text);

// Adds (replacing one with the same key) an in-between chart for the drawing exposed at `frame`.
// The chart runs to the next different drawing on the layer. Returns false when there is no
// drawing at `frame`.
bool addChart(Document *doc, Uid layer, int frame, int count, ChartSpacing spacing,
    const QVector<double> &custom = {});
void removeChart(Document *doc, Uid layer, const QString &fromDrawing);

// Creates / edits the dialogue entry spanning [from, to] (existing overlapping entries are
// trimmed or replaced). Empty text and speaker removes the range instead.
void setDialogue(Document *doc, int from, int to, const QString &speaker, const QString &text);
void clearDialogue(Document *doc, int from, int to);

// Camera / memo text on the frames [from, to] (empty text clears).
void setNote(Document *doc, NoteColumn column, int from, int to, const QString &text);

} // namespace timesheet
} // namespace wp
