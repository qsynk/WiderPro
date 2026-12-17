#pragma once

#include "core/Document.h"

class QPainter;
namespace wp::references {
QImage capture(const Scene &scene, const Layer *layer, int frame);
QString readImage(const QString &path, QImage *out);
QString loadNeighbours(Document &doc, const QString &episodePath);
QString apply(Document &doc, const QVector<CelReference> &refs);
void paint(QPainter &p, const Document &doc);
} // namespace wp::references
