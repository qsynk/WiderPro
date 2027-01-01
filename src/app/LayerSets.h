#pragma once

#include "core/Document.h"

#include <QStringList>

// Layer sets: which layers are seen, and how strongly, under a name.
namespace wp::layersets {

// The layers as they are now.
LayerSet capture(const Document &doc, const QString &name);
void save(Document &doc, const QString &name); // A new set
void update(Document &doc, int index); // To how the layers are now
void rename(Document &doc, int index, const QString &name);
void remove(Document &doc, int index);
// Shows the set. Layers made after it was saved stay as they are.
void show(Document &doc, int index);
// True when the layers look as the set says.
bool isShown(const Document &doc, int index);
QString nextName(const Document &doc);
// One picture of the current frame per set into `folder`. The files written,
// or an empty list with `error` set.
QStringList exportPictures(const Document &doc, const QString &folder, QString *error = nullptr);

} // namespace wp::layersets
