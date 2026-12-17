#pragma once

#include "geom/LineWidth.h"
#include "tools/Tool.h"
#include "tools/ToolSupport.h"

namespace wp {

// Adjust Line Width (G30): brush over vector strokes to thicken, thin or set
// their width point by point. One undo step per drag.
class AdjustWidthTool : public Tool {
    Q_OBJECT

public:
    struct Settings {
        geom::WidthMode mode = geom::WidthMode::Thicken;
        double size = 24.0; // Brush diameter, stage units
        double strength = 0.25; // 0..1
        double setWidth = 3.0; // Stage units (Set mode)
        double falloff = 0.5;
        bool pressure = true;
    };

    QString id() const override { return QStringLiteral("adjust-line-width"); }
    QString name() const override { return tr("Adjust Line Width"); }
    Category category() const override { return Category::InkPaint; }
    int order() const override { return 65; }
    QString description() const override
    {
        return tr("Brush over vector lines to thicken, thin or set their width.");
    }
    double brushCursorSize() const override { return m_settings.size; }
    bool hasBrushSize() const override { return true; }
    double brushSize() const override { return m_settings.size; }
    void setBrushSize(double size) override;
    double brushSizeMaximum() const override { return 300; }

    void press(const ToolEvent &e) override;
    void move(const ToolEvent &e) override;
    void release(const ToolEvent &e) override;
    void cancel() override;
    QWidget *createOptionsWidget(QWidget *parent) override;
    QWidget *createOptionsBar(QWidget *parent) override;
    void saveSettings(QSettings &s) const override;
    void loadSettings(QSettings &s) override;

    Settings &settings() { return m_settings; }

private:
    void dab(const ToolEvent &e);
    void notifyOptions() { emit optionsChanged(); }

    Settings m_settings;
    DrawingEdit m_edit;
    QPointF m_last;
    float m_pressure = 1.0f;
    bool m_active = false;
    bool m_changed = false;
};

} // namespace wp
