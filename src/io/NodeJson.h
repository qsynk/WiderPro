#pragma once

#include "core/nodes/Looks.h"
#include "core/nodes/NodeGraph.h"

#include <QJsonObject>

namespace wp::io {

// A node graph, or a part of one (a saved look), as JSON.
QJsonObject nodesToJson(const NodeGraph &graph);
// What cannot be read is left out: unknown kinds, lines to nothing, loops.
NodeGraph nodesFromJson(const QJsonObject &obj);

QJsonObject lookToJson(const Look &look);
Look lookFromJson(const QJsonObject &obj);

// The looks the user saved, one file each, in `folder` (empty: the user's).
QString looksFolder();
QStringList savedLooks(const QString &folder = looksFolder()); // Names
Look loadLook(const QString &name, const QString &folder = looksFolder());
bool saveLook(const Look &look, const QString &folder = looksFolder());
bool removeLook(const QString &name, const QString &folder = looksFolder());

} // namespace wp::io
