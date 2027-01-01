#pragma once

#include "core/Types.h"

#include <QColor>
#include <QCursor>
#include <QKeySequence>
#include <QObject>
#include <QPointF>
#include <QRectF>
#include <QSettings>

#include <optional>

class QKeyEvent;
class QPainter;
class QWidget;

namespace wp {

class CanvasView;
class Document;
class ToolManager;

// One pointer event on the canvas, already converted for tools.
struct ToolEvent {
    QPointF stagePos; // Stage (scene) coordinates
    QPointF viewPos; // Canvas widget coordinates
    float pressure = 1.0f; // Mapped through the pressure curve (mouse: 1)
    float rawPressure = 1.0f; // Straight from the tablet
    float tiltX = 0.0f; // Degrees
    float tiltY = 0.0f;
    float rotation = 0.0f; // Pen barrel rotation, degrees
    bool isTablet = false;
    bool isEraserTip = false; // Pen flipped to its eraser end
    Qt::MouseButton button = Qt::LeftButton;
    Qt::MouseButtons buttons = Qt::LeftButton;
    Qt::KeyboardModifiers modifiers;
    qint64 timestampMs = 0;
};

// The end of the line being drawn, for the canvas to lead on to the pen.
struct StrokeLead {
    QPointF tip; // Stage: where the drawn line ends now
    double width = 1; // Stage units
    QColor colour;
};

// Edit menu commands forwarded to the active tool while the canvas has focus.
enum class EditAction {
    Cut,
    Copy,
    Paste,
    Delete,
    SelectAll,
    Deselect,
    FlipHorizontal,
    FlipVertical,
    Rotate90CW,
    Rotate90CCW,
};

// Base class of every canvas tool. Subclasses register themselves with
// WP_REGISTER_TOOL(ClassName) in their .cpp file; the toolbar, menus and
// shortcuts are built from the registry automatically.
class Tool : public QObject {
    Q_OBJECT

public:
    enum class Category {
        Selection,
        Drawing,
        InkPaint,
        Shapes,
        Utilities,
        Navigation,
        Animation,
        Paperless,
    };
    static QString categoryName(Category c);

    explicit Tool(QObject *parent = nullptr);

    virtual QString id() const = 0; // "brush"
    virtual QString name() const = 0; // "Brush"
    virtual Category category() const = 0;
    virtual int order() const { return 100; } // Position inside its category
    virtual QString iconName() const; // Default "tools/<id>" (resources/icons/tools/<id>.svg)
    virtual QKeySequence defaultShortcut() const { return {}; }
    virtual QString description() const { return {}; } // One-line help for the tooltip/status bar
    virtual QCursor cursor() const { return Qt::CrossCursor; }
    // Canvas draws a circle of this diameter (stage units) at the pointer; 0 = none.
    virtual double brushCursorSize() const { return 0; }
    // The shape of that outline: height over width, and degrees counter-clockwise.
    virtual double brushCursorRoundness() const { return 1; }
    virtual double brushCursorAngle() const { return 0; }

    // Brush-like tools expose their size (stage pixels) and opacity (0..1)
    // for the tool sliders next to the canvas, quick resize and shortcuts.
    // Setters emit optionsChanged() so every view of the options updates.
    virtual bool hasBrushSize() const { return false; }
    virtual double brushSize() const { return 0; }
    virtual void setBrushSize(double) {}
    virtual double brushSizeMaximum() const { return 500; }
    virtual bool hasBrushOpacity() const { return false; }
    virtual double brushOpacity() const { return 1; }
    virtual void setBrushOpacity(double) {}

    virtual void activate() { }
    virtual void deactivate() { }
    virtual void press(const ToolEvent &) { }
    virtual void move(const ToolEvent &) { } // While a button is held
    virtual void release(const ToolEvent &) { }
    virtual void hover(const ToolEvent &) { } // No button held
    virtual void doubleClick(const ToolEvent &) { }
    // The wheel turned `steps` notches. True: the tool used it, else it zooms.
    virtual bool wheel(const ToolEvent &, double /*steps*/) { return false; }
    virtual bool keyPress(QKeyEvent *) { return false; }
    virtual bool keyRelease(QKeyEvent *) { return false; }
    // Return true for keys the tool needs right now (e.g. Return to finish a
    // polyline). The canvas then delivers them to keyPress() instead of letting
    // a global shortcut (Return = play) take them.
    virtual bool wantsKey(const QKeyEvent *) const { return false; }
    virtual void cancel() { } // Esc, tool switch or frame change mid-gesture
    // Painter is in canvas widget coordinates; use CanvasView::stageToView().
    virtual void paintOverlay(QPainter &, const CanvasView &) { }
    // Where, in canvas coordinates, paintOverlay() may have changed since the
    // last repaint (empty: nowhere). nullopt: anywhere, so everything is
    // painted again. Tools that draw say it, to keep up with the pen.
    virtual std::optional<QRectF> overlayArea(const CanvasView &) const { return std::nullopt; }
    // While a stroke is drawn: where its line ends, when the canvas may draw
    // on from there to the pen and a little ahead of it. nullopt: it may not.
    virtual std::optional<StrokeLead> strokeLead() const { return std::nullopt; }
    // Tool Properties panel content (owned by the caller). Null = no options.
    virtual QWidget *createOptionsWidget(QWidget *) { return nullptr; }
    // Compact single-row options shown in the tool options bar above the
    // canvas (the 3-6 most used settings). Null = the bar shows the tool name
    // and a button to open Tool Properties. Keep it in sync with the tool's
    // settings (connect to optionsChanged to rebuild).
    virtual QWidget *createOptionsBar(QWidget *) { return nullptr; }
    virtual bool handleEditAction(EditAction) { return false; }

    // Persisted per tool under "tools/<id>/". Called on startup/shutdown.
    virtual void saveSettings(QSettings &) const { }
    virtual void loadSettings(QSettings &) { }

    Document *document() const { return m_doc; }
    CanvasView *canvas() const { return m_canvas; }
    ToolManager *toolManager() const { return m_manager; }
    void setContext(Document *doc, CanvasView *canvas, ToolManager *manager);

    void requestRepaint() { emit overlayChanged(); }
    void showMessage(const QString &message, int timeoutMs = 3000);

signals:
    void overlayChanged();
    void optionsChanged(); // Options widget should re-read its values

private:
    Document *m_doc = nullptr;
    CanvasView *m_canvas = nullptr;
    ToolManager *m_manager = nullptr;
};

} // namespace wp
