#pragma once

#include <QString>

namespace wp {

class CutterTool;
class Document;

// What is usually done with a selection area (the bar under it, and connected
// apps). Each is one undo step. False when nothing happened; `why` then says
// why, where there is something to say.
namespace selsteps {

    // Paints the selected area of the current art layer with the current colour.
    bool fill(Document &doc, QString *why = nullptr);
    // Takes away what is inside. Lines and shapes are cut at the edge by
    // `cutter`, which also puts the piece on the clipboard.
    bool clear(Document &doc, CutterTool *cutter, QString *why = nullptr);
    // The selected pixels of the current drawing on a layer of their own.
    bool copyToLayer(Document &doc, QString *why = nullptr);

} // namespace selsteps
} // namespace wp
