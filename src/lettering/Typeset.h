#pragma once

#include <QFont>
#include <QJsonObject>
#include <QPainterPath>
#include <QString>
#include <QStringList>

namespace wp::lettering {

// How words look. Sizes are in the units of the drawing (page pixels).
struct TextStyle {
    QString family; // Empty: the font of the interface
    double size = 32.0;
    bool bold = false;
    bool italic = false;
    int align = 1; // 0 left, 1 centre, 2 right
    double leading = 1.0; // Of the font's line spacing
    double tracking = 0.0; // Extra space between letters, percent of the size
    bool upper = false;
    bool vertical = false;
    bool ruby = false;
    bool combineDigits = true;
    double edge = 0.0; // Width of an outline around the letters; 0: none
    // Features of the font that are switched on or off: "smcp liga=0 ss01".
    QString features;
    // Path data around the origin (like "M0 0C10 0 20 5 30 5"). `curve`: the
    // words run along it, one line. `shape`: they wrap inside it.
    QString curve, shape;
};

// The inside of a shape that words have to stay in: half extents around the
// origin. Without one, words start at the origin.
struct Region {
    bool ellipse = false;
    double a = 0, b = 0;
};

struct Typeset {
    QPainterPath letters;
    QStringList lines; // As wrapped
    bool overflow = false; // Did not fit into the region or the width
    QString missing; // Characters that no font has
};

// The font of `style` at a pixel size, with fonts for Korean, Japanese and
// Chinese to fall back on.
QFont fontFor(const TextStyle &style, double pixelSize);

// Lays words out. With a region: wrapped to its shape and centred in it.
// Without one: from the origin down, wrapped at `wrapWidth` when that is above 0.
Typeset setType(const QString &text, const TextStyle &style, const Region *region = nullptr,
    double wrapWidth = 0);

// Whether the words can be set in the region without overflowing; cheaper than
// setType().
bool fits(const QString &text, const TextStyle &style, const Region &region);

// Characters of `text` that neither the font nor its fallbacks have.
QString missingGlyphs(const QString &text, const TextStyle &style);

// For project files: only what differs from a plain style is written.
void writeStyle(const TextStyle &style, QJsonObject &object);
TextStyle readStyle(const QJsonObject &object);

} // namespace wp::lettering
