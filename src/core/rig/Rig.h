#pragma once
#include "core/Animation.h"
#include "widerpro_rs.h"

#include <QJsonObject>
#include <QVector>

#include <memory>

namespace wp {
class Layer;
class Document;
struct Joint {
    QString name;
    QPointF a, b;
    int parent = -1;
    double radius = 32, low = -180, high = 180;
    LayerTransform keys; // Rotation in degrees, ScaleX for reach, PosZ for stacking.
    bool swing = false;
    WpSpring spring { 35, .13, 700, 0 };
    int copy = -1, look = -1;
    double angle(int frame) const;
    void key(int frame, double degrees, double scale = 1.);
};
struct PaintWeight {
    QPointF at;
    double radius;
    int joint;
};
struct RigFrame {
    QVector<WpBone> bones;
    QVector<WpRigPose> poses;
};
struct RigCache;
struct Rig {
    bool enabled = true;
    QVector<Joint> joints;
    QVector<WpPin> pins;
    QVector<PaintWeight> paint;
    QMap<QString, QVector<double>> poses;
    std::shared_ptr<RigCache> cache;
    RigFrame at(int frame) const;
    RigFrame solve(int frame, const WpPin *pull = nullptr) const;
    bool pull(int frame, WpPin pin);
    bool valid() const;
    QVector<double> angles(int frame) const;
    void apply(
        int frame, const QVector<double> &a, const QVector<double> &b, double mix, bool mirror);
    QList<int> frames() const;
    void resetCache();
};
namespace rig {
    inline WpRigPoint point(QPointF p)
    {
        return { p.x(), p.y() };
    }
    inline QPointF point(WpRigPoint p)
    {
        return { p.x, p.y };
    }
    QTransform attachment(const Layer &layer, int frame);
    QVector<int> order(const Layer &parent, int frame);
    QJsonObject toJson(const Rig &r);
    std::shared_ptr<const Rig> fromJson(const QJsonObject &o);
    bool validTree(const Layer &layer);
    QList<int> keys(const Layer &layer);
    bool hasKey(const Layer &layer, int f);
    void moveKeys(Document &doc, const Layer &layer, int from, int to);
}
}
