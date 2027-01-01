#pragma once

#include "tools/drawing/HoldShape.h"
#include "tools/Tool.h"
#include "tools/StayInside.h"
#include "tools/ToolSupport.h"

#include <QVariantMap>

class QTimer;

namespace wp {

// Pencil: centreline strokes (StrokeType::Pencil) on vector art, hard
// anti-aliased lines on bitmap art. Shift+drag draws a straight line.
class PencilTool : public Tool {
    Q_OBJECT

public:
    struct Settings {
        double size = 2.0; // Stage units
        double minSizeRatio = 0.3; // Width at zero pressure, fraction of size
        bool pressureSize = true;
        int cap = 0; // 0 round, 1 flat, 2 square
        int join = 0; // 0 round, 1 miter, 2 bevel
        double smoothing = 0.3;
        int stabilizerMode = 1; // Stabilizer::Mode
        double stabilizerAmount = 0.2;
        bool lineBuilding = true;
        bool smartShape = true; // Hold to shape
        bool drawBehind = false;
        bool stayInside = false; // Bitmap: do not paint outside the closed area under the stroke start
        int stayInsideRefer = 0; // stayinside::Refer
        bool snapEnds = false; // Vector: stroke ends snap to nearby lines (G20)
        double snapRadius = 10.0; // Screen pixels
        bool postCorrection = false; // Vector: simplify and smooth the finished stroke
        double postStrength = 0.5;
        int traceLine = 0; // 0 off, 1 red (highlight), 2 blue (shadow), 3 green (secondary)
    };

    QString id() const override { return QStringLiteral("pencil"); }
    QString name() const override { return tr("Pencil"); }
    Category category() const override { return Category::Drawing; }
    int order() const override { return 20; }
    QKeySequence defaultShortcut() const override { return QKeySequence(QStringLiteral("Alt+/")); }
    QString description() const override
    {
        return tr("Pencil line. Hold Shift for a straight line.");
    }
    double brushCursorSize() const override { return m_settings.size; }

    bool hasBrushSize() const override { return true; }
    double brushSize() const override { return m_settings.size; }
    void setBrushSize(double size) override;
    double brushSizeMaximum() const override { return 300; }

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
    const Settings &settings() const { return m_settings; }
    QVariantMap toVariant() const;
    void fromVariant(const QVariantMap &m);

    // Quick trace-line selector: 0 = normal pencil, 1..3 = red/blue/green
    // trace line drawn into the layer's ColourTrace sub-layer.
    void setTraceLine(int index);
    // Off for scripted strokes, which must land exactly where they are given.
    void setGridSnap(bool on) { m_gridSnap = on; }
    // Colour strokes are drawn with (a trace swatch while a trace line is selected).
    ColorId strokeColor() const;

    static Qt::PenCapStyle capFromIndex(int i);
    static Qt::PenJoinStyle joinFromIndex(int i);

private:
    // Tells the other settings UI (options bar <-> Tool Properties panel) to
    // re-read; debounced so a slider drag is not rebuilt under the cursor.
    void notifyOptions();
    QVector<StrokePoint> effectivePoints() const;
    void addPoints(const QVector<StrokePoint> &stagePoints);
    void paintSegment(const StrokePoint &a, const StrokePoint &b, bool dotOnly);
    void drawBitmapSegment(const StrokePoint &a, const StrokePoint &b, bool dotOnly);
    void redrawBitmap();
    void clipOverflow(const QRectF &localRect);
    void finishVector();
    VectorStroke makeStroke(const QVector<StrokePoint> &localPoints) const;
    bool mergeWithExisting(ArtContent &art, VectorStroke &stroke);

    void prepareTraceLayer();

    Settings m_settings;
    DrawingEdit m_edit;
    QTimer *m_notifyTimer = nullptr;
    HoldShape m_hold;
    QVector<StrokePoint> m_shape;
    QPointF m_pointer;
    void recognizeShape();
    void applyShape();
    Stabilizer m_stabilizer;
    QVector<StrokePoint> m_stagePoints; // Freehand points (stage coordinates)
    QRectF m_changed; // Painted since the canvas was told
    stayinside::Region m_overflow; // Anti-overflow region of the running bitmap stroke
    QVector<QTransform> m_copies;
    StrokePoint m_start;
    StrokePoint m_straightEnd;
    bool m_straight = false;
    bool m_bitmap = false;
    bool m_active = false;
    bool m_gridSnap = true;
};

} // namespace wp
