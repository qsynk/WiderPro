#pragma once

#include "core/Scene.h"

#include <QRectF>

class QPainter;

namespace wp::startpictures {

// The small paintings on the cards of the start screen. They fill `r` and keep
// their proportions; what goes over the edge is for the caller to clip.
void paint(QPainter &p, const QRectF &r, ProjectKind kind);
void paintEverything(QPainter &p, const QRectF &r);

} // namespace wp::startpictures
