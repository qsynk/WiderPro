#pragma once

#include "core/Document.h"

#include <QStringList>

namespace wp::corrections {

// Director correction layers (G182): drawing layers with Layer::correction
// set. They draw in their colour, stay out of output renders unless
// Renderer::Options::includeCorrections is set, and are switched as a group.

// New correction layer above the current layer (one undo step, together with
// the timesheet note on the current frame). Returns it.
Layer *create(Document &doc, const CorrectionInfo &info, const QString &name = {});
// Authors of the scene's correction layers, sorted, without duplicates.
QStringList authors(const Scene &scene);
// Correction layers, top to bottom.
QVector<Uid> layers(const Scene &scene);
// Shows or hides all correction layers (empty `author` = every author), one undo step.
// Returns the number of layers changed.
int setVisible(Document &doc, bool visible, const QString &author = {});
// Shows only the corrections of `author` and hides the rest (one undo step).
int showOnlyAuthor(Document &doc, const QString &author);
// Timesheet note text of a correction layer, e.g. "Animation Director (Tanaka) 2026-01-05: name".
QString noteText(const Layer &layer);
// The lines for every correction layer (for the timesheet notes list and export).
QStringList noteLines(const Scene &scene);

} // namespace wp::corrections
