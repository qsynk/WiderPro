#pragma once

#include "tools/Tool.h"
#include "tools/ToolSupport.h"

namespace wp {

// Pressure-sensitive brush. On vector art layers it creates variable-width
// Brush strokes (filled outlines that keep their palette colour id); on bitmap
// art layers it paints soft round dabs into the pixel canvas.
// Also the reference implementation for other drawing tools.
class BrushTool : public Tool {
    Q_OBJECT

public:
    struct Settings {
        double maxSize = 8.0; // Stage units (pixels at 100%)
        double minSizeRatio = 0.15; // Width at zero pressure, as a fraction of maxSize
        bool pressureSize = true;
        bool pressureOpacity = false; // Bitmap only
        double opacity = 1.0;
        double hardness = 0.8; // Bitmap only
        double spacing = 0.15; // Bitmap dab spacing, fraction of size
        double smoothing = 0.3; // Post-stroke smoothing 0..1
        int stabilizerMode = 1; // Stabilizer::Mode
        double stabilizerAmount = 0.25;
        bool drawBehind = false; // New strokes go under existing art
    };

    QString id() const override { return QStringLiteral("brush"); }
    QString name() const override { return tr("Brush"); }
    Category category() const override { return Category::Drawing; }
    int order() const override { return 10; }
    QKeySequence defaultShortcut() const override { return QKeySequence(QStringLiteral("Alt+B")); }
    QString description() const override
    {
        return tr(
            "Pressure-sensitive brush. Vector strokes on vector art, soft paint on bitmap art.");
    }
    double brushCursorSize() const override { return m_settings.maxSize; }

    void press(const ToolEvent &e) override;
    void move(const ToolEvent &e) override;
    void release(const ToolEvent &e) override;
    void cancel() override;
    void paintOverlay(QPainter &p, const CanvasView &view) override;
    QWidget *createOptionsWidget(QWidget *parent) override;
    QWidget *createOptionsBar(QWidget *parent) override;
    void saveSettings(QSettings &s) const override;
    void loadSettings(QSettings &s) override;

    Settings &settings() { return m_settings; }

private:
    void addPoints(const QVector<StrokePoint> &stagePoints);
    void paintDab(const StrokePoint &local);
    void finishVector();
    VectorStroke makeStroke(const QVector<StrokePoint> &localPoints) const;

    Settings m_settings;
    DrawingEdit m_edit;
    Stabilizer m_stabilizer;
    QVector<StrokePoint> m_stagePoints; // Stroke in progress (stage coordinates)
    QPointF m_strokeStartStage;
    double m_dabDistance = 0;
    QPointF m_lastDabLocal;
    bool m_bitmap = false;
    bool m_active = false;
};

} // namespace wp
