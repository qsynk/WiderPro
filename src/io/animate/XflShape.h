#pragma once
#include "XflSource.h"

#include <QPainter>

namespace wp::io::xfl {
bool drawShape(QPainter &p, const Node &shape);
}
