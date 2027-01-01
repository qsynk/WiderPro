#pragma once

#include <QAbstractButton>
#include <QString>
#include <QVector>
#include <QWidget>

namespace wp {

// A large choice of the start screen: a drawing, a name and a line under it.
class StartTile : public QAbstractButton {
    Q_OBJECT

public:
    StartTile(const QString &iconName, const QString &name, const QString &detail,
        QWidget *parent = nullptr);
    void setDetail(const QString &detail);
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

protected:
    void paintEvent(QPaintEvent *event) override;
    void enterEvent(QEnterEvent *event) override;
    void leaveEvent(QEvent *event) override;

private:
    QString m_iconName, m_detail;
};

// Places its widgets in as many equal columns as fit, row after row.
class FlowGrid : public QWidget {
    Q_OBJECT

public:
    explicit FlowGrid(int minimumColumnWidth, QWidget *parent = nullptr);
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

    int m_minimum;
    QVector<QWidget *> m_items;
};

} // namespace wp
