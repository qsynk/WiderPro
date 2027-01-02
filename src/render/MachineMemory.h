#pragma once

#include <QtGlobal>

namespace wp::machine {

// The computer's memory in bytes; 8 GB when it cannot be told.
qint64 memoryBytes();
// What this program holds of it now; 0 when it cannot be told.
qint64 usedBytes();
// What finished animation frames may take: 300 MB of an 8 GB computer, more
// with more, never above a quarter of it.
int frameCacheMiB();

} // namespace wp::machine
