#pragma once

#include <QColor>

namespace wp::paint {
// Interpolation in sRGB or in perceptually uniform Oklab, with linear alpha.
QColor interpolate(const QColor &from, const QColor &to, double amount, bool perceptual);
}
