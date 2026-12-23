#include "XflShape.h"

#include <QPainterPath>
#include <QRegularExpression>

#include <cmath>

namespace wp::io::xfl {
namespace {
    QColor colour(const Node &solid)
    {
        QColor c(solid.attr("color").isEmpty() ? "#000000" : solid.attr("color"));
        c.setAlphaF(std::clamp(solid.number("alpha", 1), 0., 1.));
        return c;
    }
    // XFL edge positions are twips. Hex coordinates encode signed 24.8 fixed point.
    bool pathFor(const QString &edges, QPainterPath &path)
    {
        static const QRegularExpression token(
            R"(\s*([!|/\[]|S[0-7]|#[0-9A-Fa-f]{1,6}(?:\.[0-9A-Fa-f]{1,2})?|-?(?:\d+(?:\.\d*)?|\.\d+)))");
        qsizetype pos = 0;
        auto next = [&] {
            const auto match = token.match(edges, pos, QRegularExpression::NormalMatch,
                QRegularExpression::AnchorAtOffsetMatchOption);
            if (!match.hasMatch())
                return QString();
            pos = match.capturedEnd();
            return match.captured(1);
        };
        auto number = [&] {
            QString text = next();
            bool ok;
            double value;
            if (text.startsWith('#')) {
                text.remove(0, 1);
                const auto fraction = text.contains('.')
                    ? text.section('.', 1).leftJustified(2, '0')
                    : QStringLiteral("00");
                const auto bits = (text.section('.', 0, 0) + fraction).toUInt(&ok, 16);
                value = qint32(bits) / 256.;
            } else
                value = text.toDouble(&ok);
            if (!ok || !std::isfinite(value) || std::abs(value) > 10000000)
                throw QObject::tr("Invalid Animate shape coordinate.");
            return value / 20.;
        };
        auto point = [&] {
            const auto x = number();
            return QPointF(x, number());
        };
        while (pos < edges.size()) {
            auto op = next();
            if (op.startsWith('S')) // Editor selection state, not geometry.
                continue;
            if (op == "!")
                path.moveTo(point());
            else if (op == "|" || op == "/")
                path.lineTo(point());
            else if (op == "[") {
                const auto control = point();
                path.quadTo(control, point());
            } else
                return false;
            if (path.elementCount() > 50000)
                throw QObject::tr("Animate shape is too complex.");
        }
        return !path.isEmpty();
    }
}
bool drawShape(QPainter &p, const Node &shape)
{
    QMap<int, QColor> fills;
    QMap<int, QPen> pens;
    bool complete = true;
    for (auto &style : shape.child("fills").children) {
        const auto &solid = style.child("SolidColor");
        if (solid.tag.isEmpty())
            complete = false;
        else
            fills.insert(style.integer("index", 1), colour(solid));
    }
    for (auto &style : shape.child("strokes").children) {
        auto &stroke = style.child("SolidStroke");
        auto &solid = stroke.child("fill").child("SolidColor");
        if (solid.tag.isEmpty())
            complete = false;
        else
            pens.insert(style.integer("index", 1),
                QPen(colour(solid), std::clamp(stroke.number("weight", 1), .05, 256.)));
    }
    QMap<int, QPainterPath> regions;
    QVector<QPair<QPen, QPainterPath>> strokes;
    for (auto &edge : shape.child("edges").children) {
        QPainterPath path;
        if (!pathFor(edge.attr("edges").trimmed(), path)) {
            complete = false;
            continue;
        }
        for (const auto &side : { "fillStyle0", "fillStyle1" }) {
            int index = edge.integer(side);
            if (!index)
                continue;
            if (!fills.contains(index)) {
                complete = false;
                continue;
            }
            auto &region = regions[index];
            const auto directed
                = QString::fromLatin1(side) == "fillStyle0" ? path.toReversed() : path;
            if (!region.isEmpty() && region.currentPosition() == QPointF(directed.elementAt(0)))
                region.connectPath(directed);
            else
                region.addPath(directed);
        }
        const int stroke = edge.integer("strokeStyle");
        if (pens.contains(stroke))
            strokes.append({ pens[stroke], path });
    }
    for (auto it = regions.cbegin(); it != regions.cend(); ++it)
        p.fillPath(it.value(), fills.value(it.key()));
    for (auto &line : strokes)
        p.strokePath(line.second, line.first);
    return complete && (!regions.isEmpty() || !strokes.isEmpty());
}
}
