#pragma once
#include <QImage>
#include <QLineF>
#include <QPainterPath>
#include <QPolygonF>
#include <QTransform>
#include <QVector>

#include <memory>

namespace wp::paintops {
struct RegionOptions {
    bool darkest = false;
    bool similar = false;
    bool outside = false;
    // Filled only in the preview job. Read after its future completes.
    std::shared_ptr<QVector<QLineF>> helpers;
};
QImage colourRegion(const QImage &image, QPoint seed, int tolerance, int gap,
    const RegionOptions &options, const QTransform &pixelToStage);
}

namespace wp::paintops {
QPainterPath exteriorPath(const QVector<QPainterPath> &shapes, const QVector<QPolygonF> &thin,
    const QPolygonF &frame, double gap, const RegionOptions &options, const QTransform &toStage);
}
