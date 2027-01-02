#pragma once

#include "agent/Output.h"

namespace wp::agent {

// `render NAME.ext` for the formats that are not one picture or one film:
// layered pictures, drawing sequences, timesheets, project formats of other
// studios, strips and slides. Empty (and no error): not one of these.
std::unique_ptr<Job> exportFile(const AppContext &ctx, QStringList words, const QString &revision, QString *error);
bool isExportSuffix(const QString &suffix, const QStringList &words);

// `import NAME.ext [options]` from the MCP folder: pictures, sequences, films,
// layered documents, timesheets, scenes, brushes and colour sets.
std::unique_ptr<Job> importFile(const AppContext &ctx, const QString &line, QString *error);

} // namespace wp::agent
