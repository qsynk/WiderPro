#pragma once

#include "tools/Tool.h"
#include "tools/ToolSupport.h"

#include <QHash>
#include <QImage>

#include <optional>
#include <vector>

namespace wp {

// The clone stamp: Alt-click where to copy from, then paint. Healing copies
// the grain of that place but keeps the colour of where one paints.
class CloneTool : public Tool {
    Q_OBJECT

public:
    struct Settings {
        double size = 40; // Stage pixels
        double hardness = 0.5; // 0..1
        double opacity = 1.0;
        bool heal = false;
        bool allLayers = false; // Copy from what is seen, not only this layer
    };

    QString id() const override { return QStringLiteral("clonestamp"); }
    QString name() const override { return tr("Clone Stamp"); }
    Category category() const override { return Category::Drawing; }
    int order() const override { return 60; }
    QKeySequence defaultShortcut() const override { return QKeySequence(QStringLiteral("J")); }
    QString description() const override { return tr("Alt-click where to copy from, then paint."); }

    bool hasBrushSize() const override { return true; }
    double brushSize() const override { return m_settings.size; }
    void setBrushSize(double size) override;
    double brushSizeMaximum() const override { return 500; }
    bool hasBrushOpacity() const override { return true; }
    double brushOpacity() const override { return m_settings.opacity; }
    void setBrushOpacity(double v) override;
    double brushCursorSize() const override { return m_settings.size; }

    void activate() override;
    void deactivate() override;
    void press(const ToolEvent &e) override;
    void move(const ToolEvent &e) override;
    void release(const ToolEvent &e) override;
    void cancel() override;
    void paintOverlay(QPainter &p, const CanvasView &view) override;
    QWidget *createOptionsWidget(QWidget *parent) override;
    void saveSettings(QSettings &s) const override;
    void loadSettings(QSettings &s) override;

    Settings &settings() { return m_settings; }
    std::optional<QPointF> source() const { return m_source; } // Stage
    void setSource(const QPointF &stage);

private:
    static constexpr int kTile = 64;
    void dab(const QPointF &stage, float pressure);
    // The colour to copy from `local` (drawing coordinates), premultiplied.
    QRgb sample(const QPointF &local) const;

    Settings m_settings;
    std::optional<QPointF> m_source;
    std::optional<QPointF> m_offset; // Source minus pen, kept between strokes
    DrawingEdit m_edit;
    bool m_drawing = false;
    QPointF m_last;
    BitmapCanvas m_before; // What is copied from
    QTransform m_beforeFromLocal; // Drawing coordinates to m_before's
    QPointF m_shift; // The offset in drawing coordinates, whole pixels
    QHash<quint64, std::vector<float>> m_covered; // How far each pixel is replaced
    QPointF m_pen;
};

} // namespace wp
