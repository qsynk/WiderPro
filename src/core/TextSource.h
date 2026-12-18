#pragma once
#include "core/Drawing.h"

#include <QJsonArray>
#include <QTransform>

#include <cmath>

namespace wp::typeset {
inline void setPlacement(QJsonObject &source, const QTransform &t)
{
    source["placement"] = QJsonArray { t.m11(), t.m12(), t.m21(), t.m22(), t.dx(), t.dy() };
}

inline QTransform placement(const QJsonObject &source)
{
    const auto a = source.value("placement").toArray();
    if (a.size() != 6)
        return { };
    for (const auto &v : a)
        if (!v.isDouble() || std::abs(v.toDouble()) > 1.e8)
            return { };
    return QTransform(a[0].toDouble(), a[1].toDouble(), a[2].toDouble(), a[3].toDouble(),
        a[4].toDouble(), a[5].toDouble());
}

inline void transform(FillRegion &fill, const QTransform &t)
{
    fill.path = t.map(fill.path);
    if (!fill.textSource.isEmpty()) {
        if (t.isAffine())
            setPlacement(fill.textSource, placement(fill.textSource) * t);
        else
            fill.textSource = { };
    }
}
} // namespace wp::typeset
