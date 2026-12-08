#include "render/Generators.h"

#include <QLinearGradient>
#include <QPainterPath>
#include <QRadialGradient>
#include <QtMath>

#include <cmath>

namespace wp {

void renderGenerator(
    QPainter &p, const Scene &scene, const Layer &layer, int frame, const QPolygonF &area)
{
    Q_UNUSED(frame);
    const GeneratorSettings &g = layer.generator;
    const auto col = [&](const char *key, const QColor &def) {
        const QVariant v = g.params.value(QLatin1String(key));
        return v.canConvert<QColor>() ? v.value<QColor>() : def;
    };
    const auto num = [&](const char *key, double def) {
        return g.params.value(QLatin1String(key), def).toDouble();
    };
    QPainterPath clip;
    clip.addPolygon(area);
    clip.closeSubpath();
    const QPointF centre = area.boundingRect().center();

    p.save();
    p.setPen(Qt::NoPen);
    switch (g.type) {
    case GeneratorSettings::Type::Solid:
        p.fillPath(clip, col("color", Qt::black));
        break;
    case GeneratorSettings::Type::Gradient: {
        const QColor c1 = col("color1", QColor(255, 214, 160, 150));
        const QColor c2 = col("color2", QColor(255, 255, 255, 0));
        if (g.params.value("radial").toBool()) {
            QRadialGradient grad(centre + QPointF(num("centerX", 0), num("centerY", 0)),
                std::max(1.0, num("radius", 900)));
            grad.setColorAt(0, c1);
            grad.setColorAt(1, c2);
            p.fillPath(clip, grad);
        } else {
            const double a = qDegreesToRadians(num("angle", 90));
            const double half = 0.5 * std::max(scene.width, scene.height);
            const QPointF d(std::cos(a) * half, std::sin(a) * half);
            QLinearGradient grad(centre - d, centre + d);
            grad.setColorAt(0, c1);
            grad.setColorAt(1, c2);
            p.fillPath(clip, grad);
        }
        break;
    }
    default:
        // Other generators are implemented by the compositing module.
        break;
    }
    p.restore();
}

} // namespace wp
