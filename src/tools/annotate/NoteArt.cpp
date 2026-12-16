#include "tools/annotate/NoteArt.h"

#include <QCoreApplication>
#include <QLineF>
#include <QPainterPath>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace wp::noteart {

namespace {

QString colourName(NoteColour c)
{
    return c == NoteColour::Red ? QCoreApplication::translate("wp::NoteArt", "Note Red")
                                : QCoreApplication::translate("wp::NoteArt", "Layout Blue");
}

ColorId findNamed(const PaletteList &list, const QString &name)
{
    for (const Palette &p : list.palettes)
        for (const Swatch &s : p.swatches)
            if (s.name == name)
                return s.id;
    return 0;
}

double ease(double t, int mode)
{
    switch (mode) {
    case 1:
        return t * t;
    case 2:
        return 1.0 - (1.0 - t) * (1.0 - t);
    case 3:
        return t * t * (3.0 - 2.0 * t);
    default:
        return t;
    }
}

} // namespace

ColorId ensureColour(Document *doc, NoteColour colour)
{
    if (!doc)
        return 0;
    const QString name = colourName(colour);
    if (ColorId id = findNamed(doc->scene().palettes, name))
        return id;
    doc->modifyPalettes(
        QCoreApplication::translate("wp::NoteArt", "Add Note Colour"), [&](PaletteList &pl) {
            if (pl.palettes.isEmpty()) {
                Palette p;
                p.uid = newUid();
                p.name = QCoreApplication::translate("wp::NoteArt", "Palette");
                pl.palettes.push_back(p);
            }
            pl.palettes[0].addSolid(
                name, colour == NoteColour::Red ? QColor(0xe8, 0x2f, 0x2f) : QColor(0x4a, 0x6f, 0xa5));
        });
    return findNamed(doc->scene().palettes, name);
}

Uid ensureNotesSubLayer(Document *doc, Uid layerUid, const QString &name)
{
    Layer *l = doc ? doc->scene().findLayer(layerUid) : nullptr;
    if (!l || !l->isDrawingLayer())
        return 0;
    for (const SubLayerDef &d : l->subLayers)
        if (d.role == SubLayerDef::Role::Notes)
            return d.uid;
    return doc->addSubLayer(layerUid,
        name.isEmpty() ? QCoreApplication::translate("wp::NoteArt", "Notes") : name,
        SubLayerDef::Role::Notes, ArtLayer::Overlay, ArtMode::Vector);
}

QVector<double> spacingPositions(int inbetweens, int easeMode)
{
    const int n = std::clamp(inbetweens, 0, 64);
    QVector<double> out;
    for (int i = 0; i <= n + 1; ++i)
        out.push_back(ease(double(i) / double(n + 1), easeMode));
    return out;
}

VectorStroke makeStroke(const QVector<QPointF> &points, ColorId color, double width, bool smooth)
{
    VectorStroke s;
    s.uid = newUid();
    s.type = StrokeType::Pencil;
    s.color = color;
    s.width = float(width);
    s.minWidth = float(width);
    s.smooth = smooth;
    for (const QPointF &p : points) {
        StrokePoint sp;
        sp.pos = p;
        s.points.push_back(sp);
    }
    return s;
}

VectorStroke arrowHead(const QVector<QPointF> &path, ColorId color, double width, double headSize)
{
    VectorStroke none;
    if (path.size() < 2)
        return none;
    const QPointF tip = path.last();
    // Direction from a point a little before the tip (robust against jitter).
    QPointF from = path[path.size() - 2];
    for (int i = path.size() - 2; i >= 0; --i) {
        from = path[i];
        if (QLineF(from, tip).length() >= headSize * 0.5)
            break;
    }
    const QLineF line(tip, from);
    if (line.length() < 1e-6)
        return none;
    const double base = std::atan2(line.dy(), line.dx());
    const double spread = 28.0 * std::numbers::pi / 180.0;
    const QPointF l = tip + QPointF(std::cos(base + spread), std::sin(base + spread)) * headSize;
    const QPointF r = tip + QPointF(std::cos(base - spread), std::sin(base - spread)) * headSize;
    return makeStroke({ l, tip, r }, color, width, false);
}

QVector<VectorStroke> arrowStrokes(
    const QPointF &a, const QPointF &b, ColorId color, double width, double headSize)
{
    QVector<VectorStroke> out;
    out.push_back(makeStroke({ a, b }, color, width, false));
    const VectorStroke head = arrowHead({ a, b }, color, width, headSize);
    if (head.isValid())
        out.push_back(head);
    return out;
}

QVector<VectorStroke> spacingChartStrokes(const QPointF &a, const QPointF &b, int inbetweens,
    int easeMode, ColorId color, double width, double tickLength)
{
    QVector<VectorStroke> out;
    const QLineF axis(a, b);
    if (axis.length() < 1e-6)
        return out;
    out.push_back(makeStroke({ a, b }, color, width, false));
    const QPointF normal(-axis.dy() / axis.length(), axis.dx() / axis.length());
    const QVector<double> pos = spacingPositions(inbetweens, easeMode);
    for (int i = 0; i < pos.size(); ++i) {
        const bool key = i == 0 || i == pos.size() - 1;
        const double half = tickLength * (key ? 1.0 : 0.6) / 2.0;
        const QPointF p = axis.pointAt(pos[i]);
        out.push_back(makeStroke({ p - normal * half, p + normal * half }, color, width, false));
    }
    return out;
}

FillRegion textFill(const QPointF &pos, const QString &text, double pixelSize, ColorId color,
    bool bold)
{
    FillRegion f;
    f.uid = newUid();
    f.color = color;
    QFont font;
    font.setPixelSize(std::max(1, int(std::lround(pixelSize))));
    font.setBold(bold);
    const QFontMetricsF fm(font);
    const QStringList lines = text.split(QLatin1Char('\n'));
    for (int i = 0; i < lines.size(); ++i)
        f.path.addText(pos + QPointF(0, i * fm.lineSpacing()), font, lines[i]);
    return f;
}

} // namespace wp::noteart
