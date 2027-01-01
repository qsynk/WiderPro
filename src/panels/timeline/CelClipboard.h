#pragma once

#include "core/Document.h"

#include <QObject>
#include <QString>
#include <QVector>

#include <map>

// Operations on a block of cels: the frames [from, to] of one or more drawing
// layers. Every operation is one undo step, and locked layers are left alone.
namespace wp::cels {

struct Column {
    Uid source = 0; // Layer it was taken from
    QVector<QString> cells;
    std::map<QString, Drawing> drawings; // The drawings the cells show
};

struct Block {
    QVector<Column> columns;
    int frames() const { return columns.isEmpty() ? 0 : int(columns.first().cells.size()); }
    bool isEmpty() const { return frames() == 0; }
};

// The clipboard of the program.
const Block &clipboard();
void setClipboard(Block block);

class ClipboardNotifier : public QObject {
    Q_OBJECT
signals:
    void changed();
};
ClipboardNotifier *clipboardNotifier();

Block copy(const Document &doc, const CellSelection &cells);
// The layers a block lands on when it is pasted on `top` (0 = the current
// layer): that drawing layer and the ones below it, one per column.
QVector<Uid> targetLayers(const Document &doc, int columns, Uid top = 0);
// Writes the block at `frame` of `layers`. With `insert` the cels already there
// move later instead of being replaced. The scene grows when needed. Returns
// the cells written, or an empty selection when nothing could be.
CellSelection paste(Document &doc, const Block &block, const QVector<Uid> &layers, int frame,
    const QString &text, bool insert = false);
bool cut(Document &doc, const CellSelection &cells);
// The clipboard at the selection, or at the playhead on the current layer.
CellSelection pasteClipboard(Document &doc);
// The same frames once more, right after the selection.
CellSelection duplicate(Document &doc, const CellSelection &cells);
bool clear(Document &doc, const CellSelection &cells); // Frames stay, empty
bool remove(Document &doc, const CellSelection &cells); // Later cels move up
bool reverse(Document &doc, const CellSelection &cells);
// The last drawing before each empty stretch is held to the end of the selection.
bool extend(Document &doc, const CellSelection &cells);
// Moves (or copies) the block to start at `frame` with its first layer on `top`.
CellSelection move(Document &doc, const CellSelection &cells, int frame, Uid top, bool keep);

enum class Timing { Set, Multiply, Divide, Add, Subtract };
// The frames a cel held for `length` gets under `op` by `value` (at least 1).
int retimed(int length, Timing op, int value);
// Changes how long every cel in the selection is held; later cels move along.
// A cel the selection only touches counts as a whole. Returns the cels
// afterwards, or an empty selection when nothing changed.
CellSelection retime(Document &doc, const CellSelection &cells, Timing op, int value);

enum class Repeat { None, Loop, PingPong, Hold };
// What fills the empty frames after the selection, up to the next other
// drawing: nothing, the cels again, back and forth, or the last one held.
bool repeat(Document &doc, const CellSelection &cells, Repeat mode);
// One empty frame after the cel at `frame` of each selected layer.
bool blankAfter(Document &doc, const CellSelection &cells);

} // namespace wp::cels
