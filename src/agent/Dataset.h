#pragma once
#include "agent/Store.h"
#include "io/ProjectIO.h"

namespace wp::agent {
// Both exports may run on a worker thread, with a Store opened on that thread.
// `progress` returning false cancels and leaves nothing behind.
bool exportDataset(const Store &store, const QString &folder, const QString &lesson, int rating,
    const io::Progress &progress = {});
bool validateDataset(const QString &folder);
QImage replayImage(const Replay &state, const Step &step, bool cursor);
int replayDelay(const Step &step, int mode);
bool exportReplay(
    const Store &store, const QString &path, int mode, const io::Progress &progress = {});
}
