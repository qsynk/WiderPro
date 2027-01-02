#pragma once

#include <QPointer>
#include <QWidget>

class QHBoxLayout;

namespace wp {

class BarCustomiser;
class CanvasView;
class Document;
class Tool;
class ToolManager;

namespace kit {
    class IconButton;
}

// A thin slider with a knob, its value next to it. Drag anywhere on it, click
// the number to type.
class ThinSlider : public QWidget {
    Q_OBJECT

public:
    ThinSlider(const QString &iconName, const QString &tip, QWidget *parent = nullptr);
    void setRange(double min, double max, double gamma = 1.0);
    void setValue(double value); // No signal
    double value() const { return m_value; }
    void setSuffix(const QString &suffix) { m_suffix = suffix; }
    void setDecimals(int below10) { m_decimals = below10; }
    // Shorter in a narrow window; at 2 only the icon and the number are left
    // (click to type, wheel to change).
    void setCompact(int level);
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

signals:
    void valueChanged(double value);

protected:
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;

private:
    QRectF groove() const;
    QRect number() const;
    void setFromX(double x);
    void change(double value);
    void edit();

    QString m_iconName, m_suffix;
    double m_min = 0, m_max = 1, m_value = 0, m_gamma = 1;
    int m_decimals = 0;
    bool m_drag = false;
    int m_compact = 0;
};

// The bar above the canvas: undo, brush size and opacity, the view, panels,
// search and settings. Everything else is in menus, cards and panels.
class QuickBar : public QWidget {
    Q_OBJECT

public:
    QuickBar(Document *doc, ToolManager *tools, CanvasView *canvas, QWidget *parent = nullptr);

    kit::IconButton *undoButton() const { return m_undo; }
    kit::IconButton *redoButton() const { return m_redo; }
    ThinSlider *sizeSlider() const { return m_size; }
    ThinSlider *opacitySlider() const { return m_opacity; }
    // Buttons that show or hide a panel, or run a command; at the right part.
    void addAction(QAction *action, const QString &id = {}); // `id` names it when arranged
    void addGap();
    kit::IconButton *addButton(const QString &iconName, const QString &tip);
    // Call when the last button is in: from then on the user can arrange them.
    void finishSetup();
    BarCustomiser *customiser() const { return m_customiser; }

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

protected:
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;

private:
    void followTool(Tool *tool);
    void refresh();
    QWidget *separator();

    Document *m_doc;
    ToolManager *m_tools;
    CanvasView *m_canvas;
    QPointer<Tool> m_tool;
    QHBoxLayout *m_layout;
    kit::IconButton *m_undo, *m_redo;
    ThinSlider *m_size, *m_opacity;
    kit::IconButton *m_mirror;
    BarCustomiser *m_customiser = nullptr;
};

} // namespace wp
