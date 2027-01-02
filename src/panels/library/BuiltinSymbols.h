#pragma once

#include "core/Scene.h"

#include <QString>
#include <QStringList>

#include <memory>

// A few symbols that come with the program, made by code: nothing is read from
// files, and their lines and colours can be changed like any other.
namespace wp::builtinsymbols {

QStringList ids(); // "blink", "mouths", "dust", "speed", "rain", "sparkle", "leaves"
QString title(const QString &id);
// Null for an unknown id. Drawn around the origin; 24 frames a second.
std::unique_ptr<Scene> make(const QString &id);

} // namespace wp::builtinsymbols
