#pragma once

#include "comic/EffectLines.h"
#include "tools/Tool.h"
#include "tools/ToolSupport.h"

#include <QPointer>
#include <QTimer>
#include <QVector>

namespace wp {

// Focus lines and speed lines. Drag to place them; they stay adjustable (the
// handles on the canvas and the sliders). Enter or a click elsewhere draws
// them: on a layer of their own that can be taken up again, or as ordinary
// lines into the current drawing.
class EffectLinesTool : public Tool {
    Q_OBJECT

public:
    using Settings = comic::LineSettings;
    using Line = comic::EffectLine;
    using Placement = comic::LinePlacement;

    EffectLinesTool()
    {
        // A slider in the bar says each step; they are written when it rests.
        m_settle.setSingleShot(true);
        m_settle.setInterval(500);
        connect(&m_settle, &QTimer::timeout, this, [this]() { commitChanges(); });
    }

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
    // Lines on a layer of their own, which stay adjustable.
    bool keepsEditable() const { return m_keepEditable; }
    void setKeepsEditable(bool on) { m_keepEditable = on; }
    // The layer whose lines are being adjusted, or 0.
    Uid editing() const { return m_editing; }
    // Writes the changed settings to that layer.
    void commitChanges();
    // Its lines become ordinary lines.
    void release();
    // Draws the pending lines into the current drawing (one undo step).
    bool apply();
    void discard();
    void shuffle();

protected:
    virtual bool isFocus() const = 0;

private:
    enum class Drag { None, Place, Centre, RadiusX, RadiusY, Start, End, Width, Bend };
    Drag handleAt(const QPointF &stage) const;
    QVector<QPair<Drag, QPointF>> handles() const;
    double pixel() const;
    void placeFrom(const QPointF &from, const QPointF &to, Qt::KeyboardModifiers m);

    comic::EffectLines described() const;
    // Takes up the lines of the current layer, if it has some of this kind.
    void follow();
    void stopEditing();

    Settings m_settings;
    ColorId m_colour = 0;
    Uid m_editing = 0;
    bool m_keepEditable = false; // Set by the saved options; on for a new user
    bool m_dirty = false, m_writing = false;
    QTimer m_settle;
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
