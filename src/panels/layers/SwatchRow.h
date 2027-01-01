#pragma once

#include <QColor>
#include <QVector>
#include <QWidget>

namespace wp {

// "None" and the colour labels as round swatches; with `custom`, a last one
// opens the colour dialog.
class SwatchRow : public QWidget {
    Q_OBJECT

public:
    explicit SwatchRow(const QString &title, bool custom, QWidget *parent = nullptr);

    QColor current() const { return m_current; }
    void setCurrent(const QColor &colour); // No signal

    bool hasHeightForWidth() const override { return true; }
    int heightForWidth(int width) const override;
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;
    // The swatch of the colour at `index`; 0 is none.
    QRect swatchRect(int index) const;

signals:
    void picked(const QColor &colour); // Invalid: none

protected:
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    bool event(QEvent *event) override;

private:
    int count() const;
    int columns(int width) const;

    QString m_title;
    QColor m_current;
    bool m_custom;
};

} // namespace wp
