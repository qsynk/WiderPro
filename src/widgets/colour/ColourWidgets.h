#pragma once

#include <QColor>
#include <QGradientStops>
#include <QImage>
#include <QWidget>

class QPainter;

namespace wp {

// Checkerboard used behind translucent colours.
void paintChecker(QPainter *p, const QRect &r, int cell = 6);

// Saturation/value square plus a vertical hue strip, both with handles.
class HsvPicker : public QWidget {
    Q_OBJECT

public:
    explicit HsvPicker(QWidget *parent = nullptr);
    // Hue 0..359.99, saturation/value 0..1. No signal.
    void setHsv(double h, double s, double v);
    double hue() const { return m_h; }
    double saturation() const { return m_s; }
    double value() const { return m_v; }
    QSize sizeHint() const override { return { 220, 150 }; }
    QSize minimumSizeHint() const override { return { 120, 90 }; }

signals:
    void hsvChanged(double h, double s, double v);
    void released();

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void mouseReleaseEvent(QMouseEvent *e) override;

private:
    QRect squareRect() const;
    QRect hueRect() const;
    void pick(const QPoint &pos);

    double m_h = 0, m_s = 0, m_v = 0;
    enum class Drag { None, Square, Hue } m_drag = Drag::None;
    QImage m_squareCache;
    int m_cacheHue = -1;
    QSize m_cacheSize;
};

// Horizontal alpha slider drawn over a checkerboard.
class AlphaSlider : public QWidget {
    Q_OBJECT

public:
    explicit AlphaSlider(QWidget *parent = nullptr);
    void setColor(const QColor &opaqueColor);
    void setAlpha(double a); // 0..1, no signal
    double alpha() const { return m_a; }
    QSize sizeHint() const override { return { 160, 16 }; }

signals:
    void alphaChanged(double a);
    void released();

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void mouseReleaseEvent(QMouseEvent *e) override;

private:
    void pick(int x);
    QColor m_color = Qt::black;
    double m_a = 1.0;
};

// Gradient stops bar: click to add a stop, drag to move, Delete removes.
class GradientBar : public QWidget {
    Q_OBJECT

public:
    explicit GradientBar(QWidget *parent = nullptr);
    void setStops(const QGradientStops &stops);
    const QGradientStops &stops() const { return m_stops; }
    int selected() const { return m_selected; }
    void setSelected(int index); // Emits selectionChanged
    // Programmatic edits (also emit stopsChanged).
    void setStopColor(int index, const QColor &c);
    bool removeSelected();
    int addStopAt(double pos);
    QSize sizeHint() const override { return { 200, 34 }; }

signals:
    void stopsChanged(bool finished); // finished: mouse released / discrete change
    void selectionChanged(int index);

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void mouseReleaseEvent(QMouseEvent *e) override;
    void keyPressEvent(QKeyEvent *e) override;
    bool event(QEvent *e) override;

private:
    QRect barRect() const;
    double posToValue(int x) const;
    int hit(const QPoint &p) const;
    QColor colorAt(double pos) const;

    QGradientStops m_stops;
    int m_selected = 0;
    bool m_dragging = false;
};

} // namespace wp
