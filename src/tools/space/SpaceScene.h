#pragma once

// The 3D layer as the tool sees it on the canvas: where its points fall, what
// ray a place of the canvas sends out, what stands there and which joints can
// be taken hold of.

#include "app/space/SpaceDoc.h"

#include <QHash>
#include <QPointF>
#include <QString>
#include <QVector>

#include <optional>

namespace wp::space {

// A turn and a place, for the parents of objects.
struct Frame {
    double m[3][3] { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } };
    Vec t { 0, 0, 0 };

    Vec dir(const Vec &v) const;
    Vec point(const Vec &v) const { return dir(v) + t; }
    Frame then(const Frame &inner) const; // inner first, then this
    Frame inverse() const;
    // Columns of length 1: the turn alone.
    Frame turnOnly() const;
    Vec axis(int i) const { return normalised({ m[0][i], m[1][i], m[2][i] }); }

    static Frame trs(const Vec &pos, const Vec &degrees, const Vec &scale);
    static Frame turn(const Vec &axis, double degrees);
    Vec euler() const; // Degrees about X, then Y, then Z
};

struct Joint {
    int object = 0;
    int bone = 0;
    QString name, human, objectName;
    Vec head {}, tail {}, pose {};
    // Where it is taken hold of: the joint, or the middle of the head.
    Vec at {};
};

struct Item {
    int id = 0, parent = 0;
    QString name;
    bool figure = false, visible = true, locked = false, mesh = false;
    Vec pos {}, rot {}, scl { 1, 1, 1 };
    Vec low {}, high {};
    bool boxed = false;
};

struct Camera {
    Vec eye { 3, 2, 4 }, target { 0, 0.5, 0 };
    double lens = 45, ortho = 0, roll = 0;
    Vec forward() const { return normalised(target - eye); }
    Vec right() const;
    Vec up() const;
    double distance() const { return length(eye - target); }
    double azimuth() const;
    double elevation() const;
    // The same camera looking at the same point from another side.
    void orbit(double azimuth, double elevation, double distance);
};

class SceneView {
public:
    // `space` is posed at the frame shown. `toView`: pixels of the camera
    // frame to canvas.
    void set(std::shared_ptr<const Scene3D> space, const QSize &frame, const QTransform &toView,
        const std::optional<Camera> &own);

    const Scene3D *space() const { return m_space.get(); }
    std::shared_ptr<const Scene3D> shared() const { return m_space; }
    const Camera &camera() const { return m_camera; }
    const QVector<Item> &items() const { return m_items; }
    const Item *item(int id) const;
    const QVector<Joint> &joints() const { return m_joints; } // Those with a handle
    const Joint *joint(int object, const QString &name) const;
    Frame world(int id) const;

    WpSpaceView engineView() const;
    std::optional<QPointF> project(const Vec &p) const;
    // The ray through a place of the canvas.
    void ray(const QPointF &view, Vec &from, Vec &dir) const;
    // Where that ray meets a plane; nullopt when it runs along it.
    std::optional<Vec> onPlane(const QPointF &view, const Vec &point, const Vec &normal) const;
    bool pick(const QPointF &view, WpHit &hit) const;
    // Canvas pixels one metre spans at this point.
    double pixelsPerMetre(const Vec &at) const;

private:
    std::shared_ptr<const Scene3D> m_space;
    QSize m_frame;
    QTransform m_toView;
    std::optional<Camera> m_own;
    Camera m_camera;
    QVector<Item> m_items;
    QVector<Joint> m_joints;
};

} // namespace wp::space
