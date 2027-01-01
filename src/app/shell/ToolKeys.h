#pragma once

#include <QKeySequence>
#include <QString>

#include <functional>

namespace wp {

// What tool keys do beyond choosing their tool.

// How long a tool key is held before letting go returns to the tool before.
int springHoldMs();

// What pressing the key of the chosen tool once more does
// ("input/sameKey"): nothing, back to the tool before, or the next tool of
// its family.
enum class SameKey { Nothing, Back, Family };
SameKey sameKeyAction();
// The tool to go to when the key of `current` is pressed again. `exists` says
// whether a tool can be chosen. Returns `current` when nothing changes.
QString toolAfterRepeat(const QString &current, const QString &previous,
    const std::function<bool(const QString &)> &exists);

// For a key that several tools share: the one after `current`, or the first.
// Empty when the key is not a key of tools only.
QString nextToolForKey(const QKeySequence &key, const QString &current);

} // namespace wp
