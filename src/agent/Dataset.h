#pragma once
#include "agent/Store.h"
namespace wp::agent {
bool exportDataset(const Store &store, const QString &folder, const QString &lesson, int rating);
bool validateDataset(const QString &folder);
QImage replayImage(const Replay &state, const Step &step, bool cursor);
int replayDelay(const Step &step, int mode);
bool exportReplay(const Store &store, const QString &path, int mode);
}
