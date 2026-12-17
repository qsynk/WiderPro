#pragma once

#include "core/Document.h"

namespace wp::io {

BitmapCanvas readFileObject(const QString &path, QSize canvas, QString *error);
Layer *insertFileObject(Document &doc, const QString &path, const BitmapCanvas &bitmap);
bool replaceFileObject(Document &doc, Uid uid, const QString &path, const BitmapCanvas &bitmap);
QStringList missingFileObjects(const Scene &scene);
QString nextSavePath(const QString &current);

} // namespace wp::io
