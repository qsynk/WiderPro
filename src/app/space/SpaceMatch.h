#pragma once

// The camera set to agree with a drawing: lines drawn along two directions of
// the floor give its lens and the way it looks.

#include "core/Types.h"

#include <QLineF>
#include <QString>
#include <QVector>

namespace wp {
class Document;
}

namespace wp::space {

// `lines` in stage coordinates: the first two run one way along the floor (they
// become the 3D scene's x), the next two the other way (z). Upright lines of
// the scene then agree too. The floor's middle stays where it is seen. One undo
// step; false with `error` when no camera fits the lines.
bool matchCamera(Document &doc, Uid layer, const QVector<QLineF> &lines, QString *error = nullptr);

} // namespace wp::space
