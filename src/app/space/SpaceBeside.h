#pragma once

// Work on a 3D scene that takes longer than a frame: on a thread of its own,
// with a line in the window's status bar and a Cancel button. What is
// cancelled is thrown away; nothing of it reaches the project or the disk.

#include "panels/PanelRegistry.h"

#include <QString>

#include <atomic>
#include <functional>
#include <memory>

namespace wp::space {

using Cancel = std::shared_ptr<std::atomic_bool>;

// `work` runs on the thread and must only touch what it owns or what never
// changes. `then` runs afterwards on the interface thread, unless the document
// is gone. Set the returned flag to cancel.
Cancel beside(const AppContext &ctx, const QString &label, std::function<void()> work,
    std::function<void(bool cancelled)> then);

// A message at the top of the window, if there is one.
void tell(const AppContext &ctx, const QString &text);

} // namespace wp::space
