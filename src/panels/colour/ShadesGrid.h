#pragma once

#include <QColor>
#include <QVector>
#include <QWidget>

namespace wp {

// Variants of a colour under the wheel: lighter, darker, greyer and with the
// hue turned. A click takes one; the grid stays put while picking from it.
class ShadesGrid : public QWidget {
    Q_OBJECT

public:
    static constexpr int kColumns = 7;
    static constexpr int kRows = 4;

    explicit ShadesGrid(QWidget *parent = nullptr);

    // The variant in `row` (lighter, darker, greyer, hue) and `column`.
    static QColor variant(const QColor &base, int row, int column);
    // A new base colour, unless `colour` is one of the shown variants.
    void follow(const QColor &colour);
    QColor base() const { return m_base; }
    QRect cellRect(int row, int column) const;

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

signals:
    void picked(const QColor &colour);

protected:
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void leaveEvent(QEvent *event) override;
    bool event(QEvent *event) override;

private:
    int at(const QPoint &pos) const; // row * kColumns + column, or -1

    QColor m_base = Qt::black;
    QColor m_shown = Qt::black; // The one in use, ringed
    int m_hover = -1;
};

} // namespace wp
