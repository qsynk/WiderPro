#pragma once

#include "tools/Tool.h"
#include "tools/ToolSupport.h"

#include <QPointer>
#include <QVector>

namespace wp {

// Focus lines and speed lines. Drag to place them; they stay adjustable (the
// handles on the canvas and the sliders) until Enter or a click elsewhere, and
// are then drawn as ordinary strokes in one undo step.
class EffectLinesTool : public Tool {
    Q_OBJECT

public:
    struct Settings {
        int count = 120;
        double length = 0.6; // 0..1 of the room there is
        double variation = 0.5; // 0..1
        double thickness = 8.0; // Stage units, at the widest
        double gap = 0.0; // Speed lines: clear middle of the band, 0..1
        unsigned seed = 1;
    };

    // One line, from its outer (or first) end to the other.
    struct Line {
        QPointF from;
        QPointF to;
        double width = 1.0; // Stage units, at the widest
    };

    // Where the lines are. Focus lines: centre and the radii of the clear
    // middle. Speed lines: both ends of the middle of the band and its half width.
    struct Placement {
        QPointF a;
        QPointF b; // Focus: (radius x, radius y)
        double halfWidth = 0;
    };

    Category category() const override { return Category::Shapes; }
    bool hasBrushSize() const override { return true; }
    double brushSize() const override { return m_settings.thickness; }
    void setBrushSize(double size) override;
    double brushSizeMaximum() const override { return 60; }

    void activate() override;
    void deactivate() override;
    void press(const ToolEvent &e) override;
    void move(const ToolEvent &e) override;
    void release(const ToolEvent &e) override;
    void cancel() override;
    bool wantsKey(const QKeyEvent *e) const override;
    bool keyPress(QKeyEvent *e) override;
    void paintOverlay(QPainter &p, const CanvasView &view) override;
    QWidget *createOptionsWidget(QWidget *parent) override;
    QWidget *createOptionsBar(QWidget *parent) override;
    void saveSettings(QSettings &s) const override;
    void loadSettings(QSettings &s) override;

    Settings &settings() { return m_settings; }
    const Placement &placement() const { return m_place; }
    bool isPending() const { return m_pending; }
    QVector<Line> lines() const;
    // Draws the pending lines into the current drawing (one undo step).
    bool apply();
    void discard();
    void shuffle();

protected:
    virtual bool isFocus() const = 0;

private:
    enum class Drag { None, Place, Centre, RadiusX, RadiusY, Start, End, Width };
    Drag handleAt(const QPointF &stage) const;
    QVector<QPair<Drag, QPointF>> handles() const;
    double pixel() const;
    void placeFrom(const QPointF &from, const QPointF &to, Qt::KeyboardModifiers m);

    Settings m_settings;
    Placement m_place;
    Placement m_grabbed;
    QPointF m_press;
    Drag m_drag = Drag::None;
    bool m_pending = false;
};

class FocusLinesTool : public EffectLinesTool {
    Q_OBJECT

public:
    FocusLinesTool() { settings().count = 140; }
    QString id() const override { return QStringLiteral("focuslines"); }
    QString name() const override { return tr("Focus Lines"); }
    int order() const override { return 50; }
    QString description() const override
    {
        return tr("Drag from the centre to set the clear area. Adjust, then press Enter or "
                  "click elsewhere.");
    }

protected:
    bool isFocus() const override { return true; }
};

class SpeedLinesTool : public EffectLinesTool {
    Q_OBJECT

public:
    SpeedLinesTool()
    {
        settings().count = 50;
        settings().thickness = 5;
    }
    QString id() const override { return QStringLiteral("speedlines"); }
    QString name() const override { return tr("Speed Lines"); }
    int order() const override { return 60; }
    QString description() const override
    {
        return tr("Drag in the direction of movement. Adjust, then press Enter or click "
                  "elsewhere.");
    }

protected:
    bool isFocus() const override { return false; }
};

} // namespace wp
