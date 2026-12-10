#pragma once

#include "core/Animation.h"
#include "tools/Tool.h"
#include "tools/select/BoxGizmo.h"

#include <functional>

namespace wp {

class Layer;

// Animates the transform of the current layer (or its nearest parent Peg, or
// the scene camera) with a transform box. Respects Animate Mode.
class TransformTool : public Tool {
    Q_OBJECT

public:
    struct Settings {
        bool pegMode = false; // Transform the nearest parent peg
        bool showMotionPath = true;
        bool camera = false; // Transform the scene camera
    };

    // Decomposed local transform (the channels a drag can change).
    struct Channels {
        double posX = 0, posY = 0, rotation = 0, scaleX = 1, scaleY = 1, skew = 0;
    };

    QString id() const override { return QStringLiteral("transform"); }
    QString name() const override { return tr("Transform"); }
    Category category() const override { return Category::Animation; }
    int order() const override { return 10; }
    QKeySequence defaultShortcut() const override { return QKeySequence(QStringLiteral("Shift+T")); }
    QString description() const override
    {
        return tr("Move, rotate, scale and skew the layer. Drag the pivot to change the "
                  "centre of rotation.");
    }
    QCursor cursor() const override { return Qt::ArrowCursor; }

    void activate() override;
    void deactivate() override;
    void press(const ToolEvent &e) override;
    void move(const ToolEvent &e) override;
    void release(const ToolEvent &e) override;
    void hover(const ToolEvent &e) override;
    void cancel() override;
    void paintOverlay(QPainter &p, const CanvasView &view) override;
    QWidget *createOptionsWidget(QWidget *parent) override;
    QWidget *createOptionsBar(QWidget *parent) override;
    void saveSettings(QSettings &s) const override;
    void loadSettings(QSettings &s) override;

    Settings &settings() { return m_settings; }
    // The layer being transformed (null for the camera or when none).
    Layer *targetLayer() const;
    // Box of the current target in stage coordinates (invalid when no target).
    BoxGizmo currentGizmo() const;

    // Splits a local matrix into transform channels for the given pivot.
    // `refRotation` selects the equivalent angle closest to it.
    static Channels decompose(const QTransform &local, const QPointF &pivot, double refRotation);

private:
    enum class Mode {
        Idle,
        Drag,
        Pivot,
    };

    LayerTransform &targetTransform() const;
    QTransform parentWorld(double frame) const;
    QTransform worldTransform(double frame) const;
    QRectF localBounds() const;
    void writeChannels(const Channels &c, bool pivotChanged, const QPointF &pivot);
    void apply(const std::function<void(LayerTransform &)> &fn);

    Settings m_settings;
    Mode m_mode = Mode::Idle;
    BoxGizmo m_dragGizmo; // Box at drag start
    BoxGizmo::Handle m_handle = BoxGizmo::None;
    QPointF m_pressStage;
    QTransform m_startWorld;
    LayerTransform m_start; // Transform at drag start
    int m_frame = 0;
    QString m_mergeKey;
    int m_dragCounter = 0;
    bool m_connected = false;
};

} // namespace wp
