#pragma once

// Putting things into the 3D scene of the drawing: ready shapes, the
// mannequin, letters and model files, which are read on a thread of their own.

#include "panels/PanelRegistry.h"

#include <QString>
#include <QStringList>

namespace wp::space {

// "cube", "sphere", "cylinder", "cone", "plane", "torus", "capsule",
// "stairs", "arch", "mannequin", "hand". One undo step: the layer, the object,
// and on a first object the camera that shows it. Returns the object's number,
// 0 on failure.
int insertShape(Document &doc, const QString &kind, QString *error = nullptr);
// `height` in metres.
int insertText(Document &doc, const QString &text, double height = 0.5, QString *error = nullptr);

bool isModelFile(const QString &path);
// The filter of a file dialog.
QString modelFilter();
// Reads the files one after the other on a thread, with progress and a Cancel
// button in the window. `done` (may be empty) is told how many came in.
void importModels(const AppContext &ctx, const QStringList &paths,
    const std::function<void(int)> &done = {});
bool isImporting();
void cancelImports();

// Chooses the 3D tool and shows its panel.
void openSpace(const AppContext &ctx, bool panel = true);

} // namespace wp::space
