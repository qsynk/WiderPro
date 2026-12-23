#pragma once

#include "core/Document.h"

namespace wp::io {

BitmapCanvas readFileObject(const QString &path, QSize canvas, QString *error);
Layer *insertFileObject(Document &doc, const QString &path, const BitmapCanvas &bitmap);
bool replaceFileObject(Document &doc, Uid uid, const QString &path, const BitmapCanvas &bitmap);
struct LinkedFiles {
    QStringList missing;
    QStringList unchecked; // Network paths that were deliberately not contacted.
};
// The linked sources of every timeline, without duplicates.
QStringList linkedFileSources(const Scene &scene);
// May block on slow drives, so call it off the UI thread. A network path is only
// checked when it is on the same server as the project: a received file must not
// make the app contact a server of its choosing.
LinkedFiles checkLinkedFiles(const QStringList &sources, const QString &projectPath);
QStringList missingFileObjects(const Scene &scene);
QString nextSavePath(const QString &current);

} // namespace wp::io
