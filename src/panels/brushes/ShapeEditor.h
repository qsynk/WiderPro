#pragma once

// A square sheet to draw a brush shape or a grain on. Black is where paint
// comes, grey comes in part. Also takes a picture, the clipboard, a piece of
// the page or one of the shapes that come along.

#include <QImage>
#include <QVector>
#include <QWidget>

#include <functional>
#include <memory>

class QLabel;

namespace wp {

class Document;
class RasterBrushStroke;
struct BrushPicture;

namespace kit {
    class Choice;
    class SliderBar;
    class IconButton;
}

class ShapeSheet : public QWidget {
    Q_OBJECT

public:
    enum class Tool { Pen, Brush, Eraser, Fill, Line, Ellipse };

    explicit ShapeSheet(QWidget *parent = nullptr);
    ~ShapeSheet() override;

    // Grey picture, white = paint. Scaled into the sheet.
    void setPicture(const QImage &gray);
    QImage picture() const;
    int side() const { return m_paint.width(); }
    void setSide(int side); // 64..2048; keeps the drawing

    void setTool(Tool tool) { m_tool = tool; }
    Tool tool() const { return m_tool; }
    void setSize(double size) { m_size = size; }
    void setStrength(double strength) { m_strength = strength; }
    // 1 none, 2 mirrored left to right, 4 mirrored both ways, 6 and 8 turned.
    void setSymmetry(int axes) { m_symmetry = axes; update(); }

    void undo();
    void redo();
    bool canUndo() const { return !m_undo.isEmpty(); }
    bool canRedo() const { return !m_redo.isEmpty(); }
    void clear();
    void invert();
    void fitView();

    // Where a pixel of the sheet is on the widget (for tests).
    QPointF toWidget(const QPointF &pixel) const;

    QSize sizeHint() const override { return { 520, 520 }; }
    QSize minimumSizeHint() const override { return { 260, 260 }; }

signals:
    void changed();

protected:
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void tabletEvent(QTabletEvent *event) override;

private:
    QTransform view() const; // Sheet pixels to widget
    QPointF toSheet(const QPointF &widget) const;
    QVector<QTransform> copies() const;
    void remember(); // For undo, before a change
    void press(const QPointF &pixel, double pressure);
    void move(const QPointF &pixel, double pressure);
    void release(const QPointF &pixel);
    void fill(const QPointF &pixel);
    void paintLayer(); // The stroke and its mirrored copies onto `m_paint`
    void drawStroke(QPainter &p) const;

    QImage m_paint; // Black paint on nothing; alpha = how much
    QImage m_stroke; // The stroke being drawn, before the copies
    std::unique_ptr<struct ShapeStroke> m_live;
    QVector<QImage> m_undo, m_redo;
    Tool m_tool = Tool::Pen;
    double m_size = 24, m_strength = 1.0;
    int m_symmetry = 1;
    double m_zoom = 1.0;
    QPointF m_pan, m_panFrom;
    bool m_drawing = false, m_panning = false, m_tablet = false;
    QPointF m_start, m_last;
};

// The sheet with its tools.
class ShapeEditor : public QWidget {
    Q_OBJECT

public:
    explicit ShapeEditor(QWidget *parent = nullptr);

    ShapeSheet *sheet() const { return m_sheet; }
    // For "From canvas".
    void setDocument(Document *doc);
    // Opens with `picture`; a grain is shown repeated beside the sheet.
    void open(const QString &title, const QImage &picture, bool grain);
    QImage picture() const;

    // The selection, else the visible layers, of the page as a grey picture
    // cut to what is on it; null when the page is empty.
    static QImage fromPage(const Document &doc);

signals:
    void accepted();
    void cancelled();

protected:
    void keyPressEvent(QKeyEvent *event) override;

private:
    void pickFrom(const QVector<BrushPicture> &pictures, QWidget *anchor);
    void updateTiles();

    ShapeSheet *m_sheet = nullptr;
    Document *m_doc = nullptr;
    QLabel *m_title = nullptr, *m_tiles = nullptr;
    QWidget *m_side = nullptr;
    kit::Choice *m_resolution = nullptr;
    kit::IconButton *m_fromPage = nullptr;
    bool m_grain = false;
};

} // namespace wp
