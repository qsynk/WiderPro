#pragma once

// Opens and saves projects on a worker thread, so the window keeps painting
// and never shows "Not Responding". Quick jobs finish without any dialog; long
// ones show a progress dialog that can cancel.

#include "io/ProjectIO.h"

class QWidget;

namespace wp::io {

// Runs `job` on a worker thread and returns its result. Blocks the caller, with
// a modal progress dialog when it takes longer than a moment. `cancelled` tells
// whether the user stopped it.
bool runWithProgress(QWidget *parent, const QString &label,
    const std::function<bool(const Progress &)> &job, bool *cancelled = nullptr);

// Both leave `error` empty when the user cancelled: there is nothing to report.
std::unique_ptr<Scene> loadSceneWithProgress(QWidget *parent, const QString &path, QString *error);
bool saveSceneWithProgress(
    QWidget *parent, const Scene &scene, const QString &path, QString *error);

} // namespace wp::io
