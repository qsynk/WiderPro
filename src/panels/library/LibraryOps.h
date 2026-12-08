#pragma once

#include <QImage>
#include <QSize>
#include <QString>

namespace wp {
class Document;
class Layer;
} // namespace wp

namespace wp::library {

// Folder the library lives in (created on demand).
QString ensureLibraryFolder();

// Saves `layer` (with the scene palettes) as "<folder>/<name>.wptl". Also writes
// the thumbnail. Returns the file path or an empty string.
QString saveLayerToLibrary(const Document *doc, const Layer &layer, const QString &folder,
    const QString &name, QString *error = nullptr);

// Loads a template, merges its palettes into the document (new palettes are
// added; for existing ones missing swatches are added) and inserts the layer
// with new uids. One undo step. Returns the inserted layer or nullptr.
Layer *insertTemplate(Document *doc, const QString &path, QString *error = nullptr);

// Thumbnail PNG path next to a template ("x.wptl" -> "x.png").
QString thumbnailPath(const QString &templatePath);
// Cached thumbnail, rendered (and cached) when missing or older than the template.
QImage templateThumbnail(const QString &templatePath, const QSize &size);

// Strips characters that are invalid in file names.
QString sanitizedFileName(const QString &name);

} // namespace wp::library
