#pragma once

#include <QColor>
#include <QImage>
#include <QVector>
#include <QWidget>

namespace wp {
class EditorWheel final : public QWidget {
    Q_OBJECT
public:
    enum class Harmony { Single, Complementary, Analogous, Split, Triad, Tetrad };
    enum class Mask { None, Warm, Cool, Muted, Pastel };
    explicit EditorWheel(QWidget *parent = nullptr);
    QSize sizeHint() const override { return { 200, 180 }; }
    void setColor(QColor color);
    void setHsl(bool on);
    void setHarmony(Harmony harmony);
    void setMask(Mask mask);
    QColor color() const;
    QVector<double> hues() const;
    bool permitted(double hue, double sat, double level) const;

signals:
    void picked(const QColor &color, bool finished);

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override;
    void keyPressEvent(QKeyEvent *) override;

private:
    double radius() const;
    QRectF square() const;
    void choose(QPointF pos, bool finished);
    void applyMask();
    QColor at(double h, double s, double v) const;
    bool m_hsl = false;
    Harmony m_harmony = Harmony::Single;
    Mask m_mask = Mask::None;
    double m_h = 0, m_s = 0, m_v = 0, m_alpha = 1;
    enum class Drag { Idle, Hue, Square } m_drag = Drag::Idle;
    QImage m_cache;
    double m_cachedHue = -1;
};

class ColourHistory final : public QWidget {
    Q_OBJECT
public:
    explicit ColourHistory(QWidget *parent = nullptr);
    void remember(QColor color);
    void clear();
    const QVector<QColor> &colours() const { return m_colours; }
signals:
    void chosen(QColor color);

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void contextMenuEvent(QContextMenuEvent *) override;

private:
    void persist();
    int columns() const;
    QVector<QColor> m_colours;
};
} // namespace wp
