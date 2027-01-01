#pragma once
#include "agent/Store.h"
#include "io/ProjectIO.h"

namespace wp::agent {
// What an export has to tell.
struct DatasetResult {
    QString error; // Why nothing was written; empty after a success or cancel
    QStringList leftOut; // "step 12: ..." for what could not be read
};
// Both exports may run on a worker thread, with a Store opened on that thread.
// `progress` returning false cancels and leaves nothing behind. Steps that
// cannot be read are left out and listed, in `result` and in skipped.txt.
bool exportDataset(const Store &store, const QString &folder, const QString &lesson, int rating,
    const io::Progress &progress = {}, DatasetResult *result = nullptr);
// `folder`, or `folder 2`, `folder 3`... : the first that does not exist yet.
QString freeFolderName(const QString &folder);
bool validateDataset(const QString &folder);
}
