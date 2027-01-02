#pragma once

#include <QCheckBox>
#include <QColor>
#include <QComboBox>
#include <QIcon>
#include <QPointer>
#include <QStringList>
#include <QToolButton>
#include <QVariantAnimation>
#include <QWidget>

#include <algorithm>
#include <functional>

class QPainter;
class QVBoxLayout;

namespace wp::kit {

class InlineEdit;

// The controls every tool card, panel and dialog is made of. One row is one
// setting: name and value sit inside the control, so nothing needs a second
// column and a panel can be narrow. All sizes follow the interface scale, and
// get bigger in touch mode.

// ---- Sizes and colours ---------------------------------------------------------

double scale(); // Preference "appearance/uiScale", times 1.35 in touch mode
int px(double size); // `size` at scale 1, in device independent pixels
int rowHeight(); // One setting
int iconSize();
bool touch();
void setTouch(bool on);
bool animated(); // False when the user turned interface animations off
void setAnimated(bool on);

QColor track(); // Groove of a slider or pill row
QColor filled(); // Filled part of a slider
QColor selected(); // Chosen pill or list row
QColor hover();
QColor card(); // Pop-up card and panel

// Text with "..." at the end when it does not fit.
void drawLabel(QPainter &p, const QRectF &rect, const QString &text, const QColor &color,
    int flags = Qt::AlignLeft | Qt::AlignVCenter);

// Tells when the interface scale or touch mode changes.
class KitNotifier : public QObject {
    Q_OBJECT

public:
    static KitNotifier *instance();

signals:
    void metricsChanged();
};

// ---- Controls ------------------------------------------------------------------

// "Size: 16" with the value shown as a filled bar. Drag sideways to change it
// (Shift: ten times finer), click to type, Alt-click for the default.
class SliderBar : public QWidget {
    Q_OBJECT

public:
    SliderBar(const QString &label, double min, double max, double value, int decimals,
        QWidget *parent = nullptr);

    double value() const { return m_value; }
    void setValue(double value); // No signal
    void setRange(double min, double max) { m_min = min, m_max = std::max(min, max); update(); }
    double minimum() const { return m_min; }
    double maximum() const { return m_max; }
    void setSuffix(const QString &suffix);
    QString suffix() const { return m_suffix; }
    void setLabel(const QString &label);
    QString label() const { return m_label; }
    void setIcon(const QIcon &icon);
    void setDefaultValue(double value) { m_default = value; }
    // Above 1 the low end gets more room: brush sizes.
    void setCurve(double gamma);
    // A small control at the end of the row, such as a pressure curve button.
    void setTrailing(QWidget *widget);
    QWidget *trailing() const { return m_trailing; }
    QString valueText() const;

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

    // Opens the text field.
    void edit();

signals:
    void valueChanged(double value); // By the user
    void editingFinished(); // The drag or the typing ended

protected:
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void enterEvent(QEnterEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void changeEvent(QEvent *event) override;

private:
    QRectF bar() const;
    double position(double value) const; // 0..1
    double valueAt(double position) const;
    void change(double value);

    QString m_label, m_suffix;
    QIcon m_icon;
    double m_min, m_max, m_value, m_gamma = 1.0;
    double m_default;
    int m_decimals;
    QPointer<QWidget> m_trailing;
    QPointer<InlineEdit> m_editor;
    QPointF m_pressPos;
    double m_dragPosition = 0; // 0..1, without rounding
    bool m_pressed = false, m_dragging = false, m_hover = false;
};

// A row of choices of which one is on. The highlight slides to the choice.
class PillRow : public QWidget {
    Q_OBJECT

public:
    explicit PillRow(QWidget *parent = nullptr);
    PillRow(const QStringList &texts, int current, QWidget *parent = nullptr);

    void setItems(const QStringList &texts, const QVector<QIcon> &icons = {});
    // Icons without text; the texts become tooltips.
    void setIconsOnly(bool on);
    int count() const { return int(m_texts.size()); }
    QString text(int index) const { return m_texts.value(index); }
    bool isItemEnabled(int index) const { return m_enabled.value(index, true); }
    int current() const { return m_current; }
    void setCurrent(int index); // No signal
    void setItemEnabled(int index, bool on);

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

signals:
    void picked(int index); // By the user

protected:
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    bool event(QEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;

private:
    QVector<QRectF> cells() const;
    int at(const QPointF &pos) const;
    void slideTo(int index);

    QStringList m_texts;
    QVector<QIcon> m_icons;
    QVector<bool> m_enabled;
    int m_current = -1, m_hover = -1;
    bool m_iconsOnly = false;
    QRectF m_mark; // Highlight while it moves
    QVariantAnimation m_slide;
};

// A check box that reads as a row: text on the left, a round mark on the right.
class Toggle : public QCheckBox {
    Q_OBJECT

public:
    explicit Toggle(const QString &text, QWidget *parent = nullptr);
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

protected:
    void paintEvent(QPaintEvent *event) override;
    bool hitButton(const QPoint &pos) const override { return rect().contains(pos); }
};

// A combo box that shows its choices as pills when they fit into the row, and
// otherwise as "Name  value ›" with a list.
class Choice : public QComboBox {
    Q_OBJECT

public:
    explicit Choice(const QString &label = {}, QWidget *parent = nullptr);
    void setLabel(const QString &label);
    QString label() const { return m_label; }
    bool showsPills() const;
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

protected:
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;

private:
    int labelWidth() const;
    int pillsWidth() const;
    QVector<QRectF> cells() const;
    int at(const QPointF &pos) const;

    QString m_label;
    int m_hover = -1;
};

// A title with a line that folds what is under it.
class Section : public QWidget {
    Q_OBJECT

public:
    explicit Section(const QString &title, QWidget *parent = nullptr);
    void setBody(QWidget *body);
    QWidget *body() const { return m_body; }
    QString title() const { return m_title; }
    bool isFolded() const { return m_folded; }
    void setFolded(bool folded);
    QSize sizeHint() const override;

signals:
    void foldedChanged(bool folded);

protected:
    void paintEvent(QPaintEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void enterEvent(QEnterEvent *event) override;
    void leaveEvent(QEvent *event) override;

private:
    QString m_title;
    QPointer<QWidget> m_body;
    bool m_folded = false, m_hover = false;
};

// An icon button. The chosen one of a tool strip is a filled circle.
class IconButton : public QToolButton {
    Q_OBJECT

public:
    enum class Shape { Round, Soft };
    explicit IconButton(const QString &iconName, const QString &tip = {}, QWidget *parent = nullptr);
    IconButton(QAction *action, QWidget *parent = nullptr);
    void setIconName(const QString &name);
    void setShape(Shape shape);
    // A corner mark: more tools behind this button.
    void setHasMore(bool on);
    // held() after a long press even without more behind the button.
    void setHoldable(bool on) { m_holdable = on; }
    void setExtent(int size); // At scale 1
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override { return sizeHint(); }

signals:
    void held(); // Pressed for a moment, or right-clicked

protected:
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override;
    void timerEvent(QTimerEvent *event) override;

private:
    QString m_iconName;
    Shape m_shape = Shape::Soft;
    int m_extent = 30;
    bool m_more = false;
    int m_holdTimer = 0;
    bool m_holdable = false;
};

// A floating card inside the window, next to the control that opened it. A
// press outside closes it and still reaches what is under the pointer, so
// drawing can start at once.
class Card : public QWidget {
    Q_OBJECT

public:
    explicit Card(QWidget *window);
    // Takes over `content`.
    void setContent(QWidget *content);
    QWidget *content() const { return m_content; }
    // Shows it beside `anchor`, on the side where there is room.
    void openAt(QWidget *anchor, Qt::Edge side = Qt::RightEdge);
    void openAt(const QRect &anchorInWindow, Qt::Edge side = Qt::RightEdge);
    void dismiss();
    // Stays open on presses outside.
    void setPinned(bool on) { m_pinned = on; }
    bool isPinned() const { return m_pinned; }
    QWidget *anchor() const { return m_anchor; }
    void adjust(); // After the content changed its size

signals:
    void closed();

protected:
    void paintEvent(QPaintEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;

private:
    static constexpr int kShadow = 14;
    void place();

    QPointer<QWidget> m_content, m_anchor;
    QRect m_anchorRect;
    Qt::Edge m_side = Qt::RightEdge;
    bool m_pinned = false;
};

} // namespace wp::kit
