#pragma once

// Shapes (tips) and paper grains that come with the program, drawn by code.
// All are Format_Grayscale8 with white = paint; grains repeat without a seam.

#include <QImage>
#include <QString>
#include <QVector>

namespace wp {

struct BrushPicture {
    QString id; // Stable, for code
    QString name; // Translated
    QImage image;
};

const QVector<BrushPicture> &brushShapes();
const QVector<BrushPicture> &brushGrains();
// The picture with that id; null when there is none.
QImage brushShape(const QString &id);
QImage brushGrain(const QString &id);

// A shape from any picture: its transparency when it has one, else dark = paint.
// No side is longer than 1024.
QImage shapeFromImage(const QImage &picture);

// A copy whose opposite edges meet: the picture is cross-faded with itself
// moved by half its size.
QImage seamlessGrain(const QImage &grain);

} // namespace wp
