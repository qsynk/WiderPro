#pragma once

#include <QString>
#include <QStringList>
#include <QVector>
#include <QWidget>

namespace wp {

// A picture of the keyboard with what each key does while Ctrl, Shift or Alt
// is held. The held keys of the real keyboard are followed.
class KeyboardView : public QWidget {
    Q_OBJECT

public:
    explicit KeyboardView(QWidget *parent = nullptr);

    void setModifiers(Qt::KeyboardModifiers modifiers);
    Qt::KeyboardModifiers modifiers() const { return m_modifiers; }
    // The commands on a key ("B", "F5", "Space") with the chosen modifiers.
    QStringList commandsOn(const QString &keyName) const;
    QRectF keyRect(const QString &keyName) const;

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

signals:
    void keyClicked(const QString &commandId);

protected:
    bool event(QEvent *event) override;
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void keyReleaseEvent(QKeyEvent *event) override;

private:
    struct Key {
        QString name; // Portable name, or "Ctrl"...
        QRectF unit; // In key widths
    };
    QRectF place(const QRectF &unit) const;
    int at(const QPointF &pos) const;

    QVector<Key> m_keys;
    Qt::KeyboardModifiers m_modifiers;
};

} // namespace wp
