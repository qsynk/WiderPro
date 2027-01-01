#pragma once

#include <QPainterPath>
#include <QString>

namespace wp::agent {

// Curves as text, in the notation of SVG path data: "M10 10C20 0 40 0 50 10z".
// Capitals are absolute, small letters relative. All commands are read
// (M L H V C S Q T A Z). Quadratic curves and arcs become cubic ones.
// False with the reason in `error` when the text is not a path.
bool readPath(const QString &text, QPainterPath *path, QString *error);

// The shortest useful text for `path`: M, L, C, Z with `decimals` digits.
QString writePath(const QPainterPath &path, int decimals = 1);

} // namespace wp::agent
