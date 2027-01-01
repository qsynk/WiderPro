#pragma once

#include "core/BrushPreset.h"
#include "render/brush/RasterBrushStroke.h"
#include "tools/Tool.h"
#include "tools/ToolSupport.h"
#include "tools/drawing/HoldShape.h"

#include <QTimer>

#include <memory>

namespace wp {

// Brush on brush presets (BrushLibrary, group of the "brush" tool). Bitmap art
// is painted by the raster brush engine (tips, textures, smudge, blur...);
// vector art gets variable-width Brush strokes built from the same preset
// dynamics. Size and opacity live in the preset, as in Clip Studio Paint:
// changing them changes the preset (saved a moment later).
class BrushTool : public Tool {
    Q_OBJECT

public:
    struct Settings {
        bool drawBehind = false; // New vector strokes go under existing art
        bool stayInside = false; // Bitmap: do not paint outside the closed area under the stroke start
        int stayInsideRefer = 0; // stayinside::Refer: reference layers / all other visible layers
        bool snapEnds = false; // Vector: stroke ends snap to nearby lines (G20)
        double snapRadius = 10.0; // Screen pixels
        bool postCorrection = false; // Vector: simplify and smooth the finished stroke
        double postStrength = 0.5;
        bool screenSize = false; // The size stays the same on screen at any zoom
        bool fillEnclosed = false; // Also fill the area the stroke closes
        bool holdShape = true; // Pause at the end of a stroke for a clean shape
    };

    BrushTool();
    ~BrushTool() override;

    QString id() const override { return QStringLiteral("brush"); }
    QString name() const override { return tr("Brush"); }
    Category category() const override { return Category::Drawing; }
    int order() const override { return 10; }
    QKeySequence defaultShortcut() const override { return QKeySequence(QStringLiteral("Alt+B")); }
    QString description() const override
    {
        return tr("Pressure and tilt sensitive brush with presets. Vector strokes on vector art, "
                  "textured paint on bitmap art.");
    }
    double brushCursorSize() const override { return preset().size * sizeScale(); }
    double brushCursorRoundness() const override { return preset().tip.roundness; }
    double brushCursorAngle() const override { return preset().tip.angle; }

    bool hasBrushSize() const override { return true; }
    double brushSize() const override { return preset().size; }
    void setBrushSize(double size) override;
    double brushSizeMaximum() const override { return 300; }
    bool hasBrushOpacity() const override { return true; }
    double brushOpacity() const override { return preset().opacity; }
    void setBrushOpacity(double opacity) override;

    void activate() override;
    void deactivate() override;
    void hover(const ToolEvent &e) override;
    void press(const ToolEvent &e) override;
    void move(const ToolEvent &e) override;
    void release(const ToolEvent &e) override;
    void cancel() override;
    std::optional<StrokeLead> strokeLead() const override;
    std::optional<QRectF> overlayArea(const CanvasView &view) const override;
    void paintOverlay(QPainter &p, const CanvasView &view) override;
    QWidget *createOptionsWidget(QWidget *parent) override;
    QWidget *createOptionsBar(QWidget *parent) override;
    void saveSettings(QSettings &s) const override;
    void loadSettings(QSettings &s) override;

    Settings &settings() { return m_settings; }
    // Stage units for one unit of the preset's size.
    double sizeScale() const;
    bool isShapeHeld() const { return m_hold.isHeld(); }

    // The preset being drawn with (including edits not yet saved).
    const BrushPreset &preset() const;
    // Changes the current preset's settings; saved to the library shortly.
    void editPreset(const std::function<void(BrushPreset &)> &change);
    // Writes pending preset edits to the library now.
    void flushPreset();
    // Opens the brush editor (command "brush.editSettings", if present).
    void openBrushSettings();

private:
    void reloadPreset();
    void notifyOptions(); // Debounced optionsChanged (for the tool's own sliders)
    void addPoints(const QVector<StrokePoint> &stagePoints);
    PenSample sampleFor(const StrokePoint &stage) const;
    void finishVector();
    void beginRaster(PenSample first, double tipTurn = 0);
    void finishRasterCopies();
    void applyShape(); // The held shape replaces the stroke
    void shapePaused();
    void fillEnclosed(); // Fills what the finished stroke goes round
    void paintStringOverlay(QPainter &p, const CanvasView &view); // The pulled string
    BrushPreset activePreset() const; // Preset with the tool's overrides (draw behind)

    Settings m_settings;
    mutable BrushPreset m_preset;
    mutable bool m_loaded = false;
    QTimer m_saveTimer;
    QTimer m_notifyTimer;
    DrawingEdit m_edit;
    Stabilizer m_stabilizer;
    HoldShape m_hold;
    std::unique_ptr<RasterBrushStroke> m_raster;
    BrushPreset m_strokePreset; // Preset frozen for the running stroke
    QColor m_paintColor;
    QVector<PenSample> m_stageSamples; // Stabilized stroke in stage coordinates
    QPointF m_strokeStartStage;
    QPointF m_lastPointerStage;
    float m_rotation = 0;
    qint64 m_timeMs = 0;
    bool m_bitmap = false;
    bool m_active = false;
    bool m_rasterChanged = false; // The running bitmap stroke changed pixels
    bool m_flushing = false; // flushPreset() is writing: ignore the library's echo
};

} // namespace wp
