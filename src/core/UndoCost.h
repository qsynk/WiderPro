#pragma once

#include <QtGlobal>

namespace wp {

// Implemented by undo commands that keep large data, so the History panel can
// say what a step costs.
struct UndoCost {
    virtual ~UndoCost() = default;
    virtual qint64 undoBytes() const = 0;
};

} // namespace wp
