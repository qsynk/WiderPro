#pragma once

#include "tools/Tool.h"
#include "tools/inkpaint/ColorizeMaskOps.h"

#include <QTimer>
#include <QVector>

namespace wp {

// Colorize Mask tool (roadmap G165): paint editable colour and transparent
// scribbles over rough bitmap (or vector) lines, then solve clean flat fills
// onto ArtLayer::Colour.
class ColorizeMaskTool : public Tool {
    Q_OBJECT

public:
    enum class StrokeMode {
        Colour = 0, // Paint key stroke in the active palette swatch
        Transparent = 1, // Mark a region as transparent (background / cutout)
        Erase = 2, // Erase existing Colorize Mask key strokes
    };

    struct Settings {
        StrokeMode mode = StrokeMode::Colour;
        double brushSize = 10.0;
        bool autoUpdate = false;
        colorizemask::Options solver;
    };

    explicit ColorizeMaskTool(QObject *parent = nullptr);

    QString id() const override { return QStringLiteral("colorize-mask"); }
    QString name() const override { return tr("Colorize Mask"); }
    Category category() const override { return Category::InkPaint; }
    int order() const override { return 52; }
    QString description() const override
    {
        return tr("Scribble colour key strokes over rough lines to generate flat fills. Hold "
                  "Shift for transparent regions or Alt to erase key strokes.");
    }
    QCursor cursor() const override { return Qt::CrossCursor; }
    double brushCursorSize() const override { return settings().brushSize; }

    bool hasBrushSize() const override { return true; }
    double brushSize() const override { return settings().brushSize; }
    void setBrushSize(double s) override;
    double brushSizeMaximum() const override { return 120.0; }

    void press(const ToolEvent &e) override;
    void move(const ToolEvent &e) override;
    void release(const ToolEvent &e) override;
    void cancel() override;
    void paintOverlay(QPainter &p, const CanvasView &view) override;
    QWidget *createOptionsBar(QWidget *parent) override;
    QWidget *createOptionsWidget(QWidget *parent) override;
    void saveSettings(QSettings &s) const override;
    void loadSettings(QSettings &s) override;

    static Settings &settings();

    // Public helpers for UI buttons, commands, and unit tests.
    bool addKeyStroke(const QVector<QPointF> &stagePoints, bool transparent = false);
    bool eraseKeyStrokes(const QVector<QPointF> &stagePoints);
    bool updateFlats();
    bool bakeMask();

private:
    void changed() { m_notify.start(); }

    QVector<QPointF> m_points;
    StrokeMode m_gestureMode = StrokeMode::Colour;
    bool m_active = false;
    QTimer m_notify;
};

} // namespace wp
