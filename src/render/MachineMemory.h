#pragma once

#include <QtGlobal>

namespace wp::machine {

// The computer's memory in bytes; 8 GB when it cannot be told.
qint64 memoryBytes();
// What this program holds of it now; 0 when it cannot be told.
qint64 usedBytes();
// True when hardly any of the computer's memory is left (below a tenth, or
// 400 MB): caches then give way. WIDERPRO_LOW_MEMORY=1 or 0 says so for tests.
bool isLow();
// What finished animation frames may take: 300 MB of an 8 GB computer, more
// with more, never above a quarter of it.
int frameCacheMiB();

} // namespace wp::machine
