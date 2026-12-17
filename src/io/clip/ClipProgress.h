#pragma once

// Reads a .clip file on a worker thread behind a cancellable progress dialog,
// so a large file never freezes the UI.

#include "io/clip/ClipFile.h"

class QWidget;

namespace wp::io {

// Returns false on error or when the user cancels (error says which).
bool readClipFileWithProgress(QWidget *parent, const QString &path, clip::ClipDocument *out,
    QString *error);

} // namespace wp::io
