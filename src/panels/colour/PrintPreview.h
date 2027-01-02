#pragma once
#include <QColor>

namespace wp::print {
// Approximate printable range without a device profile.
QRgb nearest(QRgb rgb);
}
