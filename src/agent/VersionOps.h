#pragma once

// Earlier versions of single drawings (core/DrawingHistory.h) for connected
// apps. A version is named by its place in the list, 1 = the newest.

#include "agent/Wpl.h"

#include <QJsonObject>

namespace wp::agent {

// Of the drawing on the current layer and frame.
Reply listVersions(Document &doc);
// version keep | back N | forget N | limit MB
Reply versionOperation(Document &doc, const QString &line);
// The picture of version N, as a tool result.
QJsonObject versionPicture(const Document &doc, int number, int size);

} // namespace wp::agent
