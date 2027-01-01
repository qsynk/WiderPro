#pragma once

#include <QString>

namespace wp {

class Document;

// The pieces tutorials are made of. Each is a layer of its own with ordinary
// shapes, so it can be moved, recoloured and removed like any drawing; its
// words stay text that the text tool can change.
namespace slideblocks {

    void addStep(Document &doc); // A numbered marker, the next number free
    void addArrow(Document &doc);
    void addCaption(Document &doc);
    void addDivider(Document &doc); // "Before" at the left, "After" at the right

} // namespace slideblocks
} // namespace wp
