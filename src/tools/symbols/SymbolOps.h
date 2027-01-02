#pragma once

#include "core/Types.h"

#include <QString>

namespace wp {

class Document;
class Layer;

namespace symbolops {

    // "Make a Symbol" for what is chosen: the part of the current drawing inside
    // the selection area if there is one, else the chosen layers.
    Layer *makeFromChoice(Document &doc, const QString &name, QString *error);
    bool canMake(const Document &doc);

} // namespace symbolops

} // namespace wp
