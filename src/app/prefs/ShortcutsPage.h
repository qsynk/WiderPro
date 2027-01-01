#pragma once

#include <QKeySequence>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QVector>
#include <QWidget>

class QComboBox;
class QHBoxLayout;
class QLabel;
class QLineEdit;
class QPushButton;
class QScrollArea;

namespace wp {

class KeyboardView;

// The commands by group, each with its keys as caps. Click "+" and press a key
// to add one, click a cap to remove it.
class ShortcutList : public QWidget {
    Q_OBJECT

public:
    explicit ShortcutList(QWidget *parent = nullptr);

    void setFilter(const QString &text);
    void reload(); // After commands or keys changed
    QStringList visibleIds() const;
    QString recording() const { return m_recording; } // Command waiting for a key
    void record(const QString &id);
    void cancelRecording();
    void reveal(const QString &id);
    QRect rowRect(const QString &id) const;

    QSize sizeHint() const override;

signals:
    void recorded(const QString &id, const QKeySequence &key);
    void removeRequested(const QString &id, const QKeySequence &key);
    void resetRequested(const QString &id);
    void recordingChanged();

protected:
    bool event(QEvent *event) override;
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void focusOutEvent(QFocusEvent *event) override;

private:
    struct Row {
        QString id; // Empty: a group title
        QString text;
    };
    struct Hit {
        enum Part { Nothing, Cap, Add, Reset };
        Part part = Nothing;
        QKeySequence key;
        QRectF rect;
    };
    QVector<Hit> parts(int row) const;
    int rowAt(int y) const;
    int rowHeightPx() const;

    QVector<Row> m_rows;
    QString m_filter, m_recording;
    int m_hover = -1;
    QPoint m_mouse;
};

// The whole page: presets, search, the list, the keyboard picture and the
// question that comes up when a key is already taken.
class ShortcutsPage : public QWidget {
    Q_OBJECT

public:
    explicit ShortcutsPage(QWidget *parent = nullptr);

    void setFilter(const QString &text);
    ShortcutList *list() const { return m_list; }
    // Gives `key` to the command as one more key; asks first when it is taken.
    void addKey(const QString &id, const QKeySequence &key);
    // The command waiting for an answer about a taken key, or empty.
    QString pendingId() const { return m_pendingId; }
    void takeOver(); // The other command loses the key
    void share(); // Tools only: each press goes to the next one
    void dismiss();

private:
    void changed();
    void showMessage(const QString &text, bool question, bool canShare);

    QComboBox *m_preset = nullptr;
    QLineEdit *m_search = nullptr;
    ShortcutList *m_list = nullptr;
    QScrollArea *m_scroll = nullptr;
    KeyboardView *m_keyboard = nullptr;
    QWidget *m_bar = nullptr;
    QLabel *m_message = nullptr;
    QPushButton *m_take = nullptr, *m_share = nullptr;
    QString m_pendingId;
    QKeySequence m_pendingKey;
};

} // namespace wp
