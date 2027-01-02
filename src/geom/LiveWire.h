#pragma once

#include <QImage>
#include <QPoint>
#include <QVector>

// The way from one pixel to another that keeps to the edges of a picture.
namespace wp::livewire {

// How strong the edge at a pixel is, 0..1020, with the picture laid on white.
int edgeStrength(const QImage &image, const QPoint &at);

// The pixel with the strongest edge within `radius` of `near` (the nearest of
// equally strong ones); `near` itself where the picture is flat.
QPoint nearestEdge(const QImage &image, const QPoint &near, int radius);

// A path of neighbouring pixels from `from` to `to`, both included. Only a
// window around the two is searched. `image` must be Format_ARGB32_Premultiplied.
QVector<QPoint> path(const QImage &image, const QPoint &from, const QPoint &to, int margin = 24);

} // namespace wp::livewire
