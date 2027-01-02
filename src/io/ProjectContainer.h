#pragma once

// The project file: one compressed, checked chunk per drawing, then the rest of
// the project, then a list of contents (rust/crates/wp-project). Written beside
// the old file and moved over it at the end, so a file is never left broken.
// A drawing that did not change is copied from an earlier file as it is.

#include "io/ProjectIO.h"

#include <QStringList>

#include <memory>
#include <optional>

namespace wp::io {

// What the last saves and the last load left behind, so that unchanged drawings
// need not be encoded again. Safe to use from several threads.
class SaveCache {
public:
    SaveCache();
    ~SaveCache();
    SaveCache(const SaveCache &) = delete;
    SaveCache &operator=(const SaveCache &) = delete;
    void clear();

    struct Data;
    Data &data() { return *m_data; }

private:
    std::unique_ptr<Data> m_data;
};

struct SaveStats {
    int encoded = 0; // Drawings and pictures compressed anew
    int copied = 0; // Taken over from an earlier file
};

struct SaveOptions {
    SaveCache *cache = nullptr;
    bool keepExisting = false; // Fail instead of replacing a file
    SaveStats *stats = nullptr;
};

// One drawing as a project file packs it: for the history of single drawings.
QByteArray packDrawingState(const Drawing &drawing); // Empty when it cannot be
std::optional<Drawing> unpackDrawingState(const QByteArray &packed);

// May run on a worker thread (save from Scene::snapshot()). `progress` is
// asked before every drawing; false cancels and leaves the old file.
bool saveProject(const Scene &scene, const QString &path, const SaveOptions &options,
    QString *error = nullptr, const Progress &progress = {});

bool isProjectContainer(const QString &path);

// A damaged drawing opens empty and is named in `missing`.
std::unique_ptr<Scene> loadProject(const QString &path, SaveCache *cache, QStringList *missing,
    QString *error = nullptr, const Progress &progress = {});

} // namespace wp::io
