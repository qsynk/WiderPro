#pragma once

#include "core/Types.h"

#include <QBrush>
#include <QColor>
#include <QGradientStops>
#include <QRectF>
#include <QVector>

namespace wp {

struct Swatch {
    enum class Type {
        Solid,
        LinearGradient,
        RadialGradient,
    };

    ColorId id = 0;
    QString name;
    Type type = Type::Solid;
    QColor color = Qt::black; // Solid colour; also the representative colour of gradients
    QGradientStops stops; // Gradient stops, positions 0..1
    double gradientAngle = 0; // Linear gradients: degrees, 0 = left to right
    bool isProtected = false; // Protected colours can't be painted over or erased

    // Brush for filling shapes. Gradients are mapped onto `bounds`.
    QBrush brush(const QRectF &bounds) const;
    QColor representativeColor() const;
};

class Palette {
public:
    Uid uid = 0;
    QString name;
    QVector<Swatch> swatches;

    const Swatch *find(ColorId id) const;
    Swatch *find(ColorId id);
    int indexOf(ColorId id) const;

    // New swatch with a fresh ColorId, appended; returns its id.
    ColorId addSolid(const QString &name, const QColor &color);

    // Same swatches and ColorIds (for day/night palette swaps).
    Palette cloned(const QString &newName) const;
    // Same colours but new ColorIds.
    Palette duplicated(const QString &newName) const;

    static Palette createDefault();
};

// Ordered palette list. Index 0 has the highest priority: when two palettes
// define the same ColorId (a clone), the first one wins.
class PaletteList {
public:
    QVector<Palette> palettes;

    const Swatch *resolve(ColorId id) const;
    QColor colorOf(ColorId id) const; // Magenta when the id is unknown
    QBrush brushOf(ColorId id, const QRectF &bounds) const;
    bool isProtected(ColorId id) const;

    Palette *findPalette(Uid uid);
    const Palette *findPalette(Uid uid) const;
    // Palette that owns `id` with the highest priority, or nullptr.
    Palette *paletteOf(ColorId id);

    // First solid swatch whose colour equals `c` (ignoring alpha if asked).
    ColorId findColor(const QColor &c) const;
    bool isEmpty() const { return palettes.isEmpty(); }
};

} // namespace wp
