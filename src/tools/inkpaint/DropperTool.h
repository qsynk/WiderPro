#pragma once

#include "tools/Tool.h"

#include <QColor>

namespace wp {

// Picks a colour from the artwork: first the topmost stroke/fill under the
// cursor (keeping its palette colour), otherwise the rendered pixel, matched to
// a swatch or added as a new one.
class DropperTool : public Tool {
    Q_OBJECT

public:
    struct Settings {
        bool addNewSwatch = true;
        bool allLayers = true;
    };

    struct Sample {
        bool valid = false;
        ColorId id = 0; // Non-zero: art colour (palette swatch)
        QColor color; // Always set when valid
        bool fromArt = false;
    };

    QString id() const override { return QStringLiteral("dropper"); }
    QString name() const override { return tr("Dropper"); }
    Category category() const override { return Category::Utilities; }
    int order() const override { return 30; }
    QKeySequence defaultShortcut() const override { return QKeySequence(QStringLiteral("Alt+D")); }
    QString description() const override
    {
        return tr("Click to pick a colour from the drawing and make it the current colour.");
    }

    void press(const ToolEvent &e) override;
    void move(const ToolEvent &e) override;
    void release(const ToolEvent &e) override;
    void cancel() override;
    void paintOverlay(QPainter &p, const CanvasView &view) override;
    QWidget *createOptionsWidget(QWidget *parent) override;
    void saveSettings(QSettings &s) const override;
    void loadSettings(QSettings &s) override;

    static Settings &settings();

    // What is under `stage` (no document change).
    Sample sample(const QPointF &stage) const;
    // Picks at `stage`: sets the current colour, adding a swatch when needed.
    bool pick(const QPointF &stage);

private:
    bool apply(const Sample &s);

    bool m_active = false;
    Sample m_sample;
    QPointF m_viewPos;
};

} // namespace wp
