#include "render/PaintMath.h"

#include <algorithm>
#include <cmath>

namespace wp::paint {
namespace {
    struct Lab {
        double l, a, b;
    };

    double linear(double v)
    {
        return v <= .04045 ? v / 12.92 : std::pow((v + .055) / 1.055, 2.4);
    }

    double srgb(double v)
    {
        v = std::clamp(v, 0., 1.);
        return v <= .0031308 ? 12.92 * v : 1.055 * std::pow(v, 1. / 2.4) - .055;
    }

    // Björn Ottosson's Oklab matrices for the D65 sRGB primaries.
    Lab oklab(QColor c)
    {
        const double r = linear(c.redF()), g = linear(c.greenF()), b = linear(c.blueF());
        const double l = std::cbrt(.4122214708 * r + .5363325363 * g + .0514459929 * b);
        const double m = std::cbrt(.2119034982 * r + .6806995451 * g + .1073969566 * b);
        const double s = std::cbrt(.0883024619 * r + .2817188376 * g + .6299787005 * b);
        return { .2104542553 * l + .793617785 * m - .0040720468 * s,
            1.9779984951 * l - 2.428592205 * m + .4505937099 * s,
            .0259040371 * l + .7827717662 * m - .808675766 * s };
    }
}

QColor interpolate(const QColor &from, const QColor &to, double amount, bool perceptual)
{
    if (amount <= 0)
        return from;
    if (amount >= 1)
        return to;
    auto mix = [&](double a, double b) { return a + (b - a) * amount; };
    const auto alpha = mix(from.alphaF(), to.alphaF());
    if (!perceptual)
        return QColor::fromRgbF(mix(from.redF(), to.redF()), mix(from.greenF(), to.greenF()),
            mix(from.blueF(), to.blueF()), alpha);
    const auto x = oklab(from), y = oklab(to);
    const double L = mix(x.l, y.l), a = mix(x.a, y.a), b = mix(x.b, y.b);
    auto cube = [](double v) { return v * v * v; };
    const double l = cube(L + .3963377774 * a + .2158037573 * b);
    const double m = cube(L - .1055613458 * a - .0638541728 * b);
    const double s = cube(L - .0894841775 * a - 1.291485548 * b);
    return QColor::fromRgbF(srgb(4.0767416621 * l - 3.3077115913 * m + .2309699292 * s),
        srgb(-1.2684380046 * l + 2.6097574011 * m - .3413193965 * s),
        srgb(-.0041960863 * l - .7034186147 * m + 1.707614701 * s), alpha);
}
} // namespace wp::paint
