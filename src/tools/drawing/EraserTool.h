#pragma once

#include "tools/Tool.h"
#include "tools/ToolSupport.h"
#include "tools/drawing/EraseOps.h"

#include "render/brush/RasterBrushStroke.h"

#include <QElapsedTimer>
#include <QPainterPath>
#include <QVariantMap>

#include <memory>
#include <vector>

class QTimer;

namespace wp {

// Round eraser. Vector art: cuts strokes and fills (protected colours are
// skipped). Bitmap art: soft DestinationOut dabs.
class EraserTool : public Tool {
    Q_OBJECT

public:
    struct Settings {
        double size = 20.0; // Stage units
        double minSizeRatio = 0.2;
        bool pressureSize = true;
        bool allArtLayers = false;
        double hardness = 0.8; // Bitmap only
        int eraseOnly = 0; // eraseops::Filter::Only: All / Current colour / Lines / Areas
        int eraseMode = 0; // 0 Normal, 1 Lasso, 2 Segment
        int tolerance = 40; // Bitmap colour tolerance for "Current colour" (0..255)
    };
    enum Mode {
        Normal = 0,
        Lasso = 1,
        Segment = 2,
    };

    QString id() const override { return QStringLiteral("eraser"); }
    QString name() const override { return tr("Eraser"); }
    Category category() const override { return Category::Drawing; }
    int order() const override { return 30; }
    QKeySequence defaultShortcut() const override { return QKeySequence(QStringLiteral("Alt+E")); }
    QString description() const override { return tr("Erase strokes, fills and bitmap pixels."); }
    double brushCursorSize() const override { return m_settings.size; }

    bool hasBrushSize() const override { return true; }
    double brushSize() const override { return m_settings.size; }
    void setBrushSize(double size) override;
    double brushSizeMaximum() const override { return 300; }

    EraserTool();
    ~EraserTool() override;

    void press(const ToolEvent &e) override;
    void move(const ToolEvent &e) override;
    void release(const ToolEvent &e) override;
    void cancel() override;
    void paintOverlay(QPainter &p, const CanvasView &view) override;
    QWidget *createOptionsWidget(QWidget *parent) override;
    QWidget *createOptionsBar(QWidget *parent) override;
    void saveSettings(QSettings &s) const override;
    void loadSettings(QSettings &s) override;

    // Segment mode click / lasso release as complete undoable edits (also used
    // by tests). They erase on the current drawing of the current layer.
    bool eraseSegmentAt(const QPointF &stagePos);
    bool eraseLasso(const QVector<QPointF> &stagePoints);
    eraseops::Filter currentFilter() const;

    Settings &settings() { return m_settings; }
    const Settings &settings() const { return m_settings; }
    QVariantMap toVariant() const;
    void fromVariant(const QVariantMap &m);

private:
    // Tells the other settings UI (options bar <-> Tool Properties panel) to
    // re-read; debounced so a slider drag is not rebuilt under the cursor.
    void notifyOptions();
    void processPoint(const QPointF &stagePos, float pressure, const ToolEvent *e = nullptr);
    // The eraser preset used by bitmap erasing (blend forced to Erase, size from the tool).
    BrushPreset eraserPreset() const;
    void syncFromPreset();
    bool rasterErase(int targetIndex, ArtContent &art, const QPointF &local, float pressure,
        const ToolEvent *e);
    void endRasters();
    void beginTargets();
    // With a sub-layer selected (and "all art layers" off) the sub-layer's own
    // art/mode is the target, not the art layer it is anchored to.
    bool onSubLayer() const { return !m_settings.allArtLayers && m_edit.subLayer() != 0; }
    ArtContent &targetArt(ArtLayer a) const { return onSubLayer() ? m_edit.art() : m_edit.art(a); }
    bool targetIsBitmap(ArtLayer a) const;

    Settings m_settings;
    DrawingEdit m_edit;
    QTimer *m_notifyTimer = nullptr;
    QVector<ArtLayer> m_targets;
    QVector<QPointF> m_lasso; // Stage points of the running lasso
    std::vector<std::unique_ptr<RasterBrushStroke>> m_rasters; // Per target (bitmap, no filter)
    BrushPreset m_strokePreset;
    qint64 m_timeMs = 0;
    float m_tiltX = 0, m_tiltY = 0, m_rotation = 0;
    QPointF m_lastLocal;
    bool m_hasLast = false;
    double m_dabCarry = 0;
    bool m_changed = false;
    bool m_active = false;
    bool m_dirty = false; // Changes not yet announced to the canvas
    QElapsedTimer m_touchTimer;
};

} // namespace wp
