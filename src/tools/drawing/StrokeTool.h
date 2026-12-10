#pragma once

#include "tools/Tool.h"
#include "tools/ToolSupport.h"

namespace wp {

// Draws Invisible strokes: zero-width paint boundaries used to close regions
// for the paint tools. Visible only with View > Show Strokes.
class StrokeTool : public Tool {
    Q_OBJECT

public:
    struct Settings {
        int mode = 0; // 0 freehand, 1 straight line
        bool connectEnds = true;
        double smoothing = 0.3;
    };

    QString id() const override { return QStringLiteral("stroke"); }
    QString name() const override { return tr("Stroke"); }
    Category category() const override { return Category::InkPaint; }
    int order() const override { return 60; }
    QKeySequence defaultShortcut() const override { return QKeySequence(QStringLiteral("Alt+V")); }
    QString description() const override
    {
        return tr("Draw invisible paint boundaries (visible with Show Strokes).");
    }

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
    QPointF snapToEnds(const QPointF &stagePos) const;
    QVector<StrokePoint> currentPoints() const;

    Settings m_settings;
    DrawingEdit m_edit;
    QVector<StrokePoint> m_points; // Stage coordinates
    QPointF m_start;
    QPointF m_end;
    bool m_straight = false;
    bool m_active = false;
};

} // namespace wp
