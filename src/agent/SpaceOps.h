#pragma once

// 3D for connected clients: `3d ...` lines of a script, `wp_get 3d`, and
// reading a model file without holding up the window.

#include "agent/Output.h"
#include "agent/Wpl.h"

#include <memory>

namespace wp::agent {

bool isSpaceOperation(const QString &verb); // "3d"
// One line: a ready thing, a pose, the view, or any operation of docs/3D.md.
// The current layer stays, so that drawing lines after it go where they did.
// `frame`: the one the script is at (`fr N`), where poses and keys go.
Reply spaceOperation(const AppContext &ctx, const QString &line, int frame);
// wp_get 3d [OBJECT|poses]
Reply describeSpace(Document &doc, const QString &what);
// wp_help 3d
QString spaceHelp();
// A script that is the one line `3d load NAME`: the file is read on a thread.
// Null with `error` empty when the script is something else.
std::unique_ptr<Job> spaceLoadJob(const AppContext &ctx, const QString &script, QString *error);

} // namespace wp::agent
