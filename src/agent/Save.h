#pragma once

// `save PATH` and `autosave` for connected apps: the project gets a file of
// its own, as after Save As in the window, and is then saved by itself.

#include "agent/Output.h"

#include <QString>

namespace wp {
class Document;
struct AppContext;
}

namespace wp::agent {

struct Reply;

// `free`: the connection is from this computer and the person allows any place.
std::unique_ptr<Job> saveProject(const AppContext &ctx, const QString &line, bool free, const QString &revision,
    QString *error);
Reply autosaveOperation(const AppContext &ctx, const QString &line, bool free);
bool autosaves(Document &doc); // The project in front is saved by itself

} // namespace wp::agent
