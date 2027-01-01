#pragma once

#include <QAbstractButton>
#include <QString>
#include <QVector>
#include <QWidget>

#include <functional>

namespace wp {

// A large choice of the start screen: a name and a line under it, and for the
// kinds of project a painting above them.
class StartTile : public QAbstractButton {
    Q_OBJECT

public:
    using Picture = std::function<void(QPainter &, const QRectF &)>;
    StartTile(const QString &name, const QString &detail, Picture picture = {}, QWidget *parent = nullptr);
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

protected:
    void paintEvent(QPaintEvent *event) override;
    void enterEvent(QEnterEvent *event) override;
    void leaveEvent(QEvent *event) override;

private:
    QString m_detail;
    Picture m_picture;
};

// Places its widgets in as many equal columns as fit, row after row.
class FlowGrid : public QWidget {
    Q_OBJECT

public:
    explicit FlowGrid(int minimumColumnWidth, QWidget *parent = nullptr, int gap = 8);
    void add(QWidget *widget);
    void clear(); // Deletes the widgets
    int columnsFor(int width) const;

    // As high as its rows need at its width.
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

protected:
    void resizeEvent(QResizeEvent *event) override;
    bool event(QEvent *event) override;

private:
    QVector<QWidget *> items() const;
    void arrange();

    int m_minimum, m_gap;
    QVector<QWidget *> m_items;
};

} // namespace wp
