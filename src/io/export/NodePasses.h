#pragma once

// The named outputs of a shot's node graph, as passes beside a picture sequence.

#include "io/export/ExportWriters.h"

namespace wp::io {

// Writes each named output of `frame` into a folder of its name next to
// `frameFile`, under the same file name and format, clear where it holds
// nothing. Does nothing without named outputs, or for layered PSD.
bool writeNodePasses(const Scene &scene, const ExportSettings &settings, int frame,
    const QString &frameFile, QString *error);

} // namespace wp::io
