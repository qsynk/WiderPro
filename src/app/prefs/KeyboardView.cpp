#include "app/prefs/KeyboardView.h"

#include "app/ActionManager.h"
#include "app/Theme.h"
#include "widgets/kit/Kit.h"
#include "widgets/kit/Panel.h"

#include <QAction>
#include <QHelpEvent>
#include <QKeyEvent>
#include <QKeySequence>
#include <QMouseEvent>
#include <QPainter>
#include <QToolTip>

#include <algorithm>

namespace wp {

namespace {

    constexpr double kWide = 15.0; // Key widths across
    constexpr double kHigh = 6.0;

    Qt::KeyboardModifier modifierOf(const QString &name)
    {
        if (name == QLatin1String("Ctrl"))
            return Qt::ControlModifier;
        if (name == QLatin1String("Shift"))
            return Qt::ShiftModifier;
        if (name == QLatin1String("Alt"))
            return Qt::AltModifier;
        return Qt::NoModifier;
    }

    QString commandText(const QString &id)
    {
        QAction *a = ActionManager::instance()->action(id);
        QString s = a ? a->text() : id;
        s.remove(QLatin1Char('&'));
        s.remove(QStringLiteral("..."));
        return s;
    }

} // namespace

KeyboardView::KeyboardView(QWidget *parent)
    : QWidget(parent)
{
    setObjectName(QStringLiteral("keyboardView"));
    setFocusPolicy(Qt::ClickFocus);
    double y = 0;
    auto row = [this, &y](std::initializer_list<std::pair<const char *, double>> keys) {
        double x = 0;
        for (const auto &k : keys) {
            const QString name = QString::fromLatin1(k.first);
            if (!name.isEmpty())
                m_keys.append({ name, QRectF(x, y, k.second, 1) });
            x += k.second;
        }
        y += 1;
    };
    row({ { "Esc", 1 }, { "", 0.5 }, { "F1", 1 }, { "F2", 1 }, { "F3", 1 }, { "F4", 1 }, { "", 0.25 },
        { "F5", 1 }, { "F6", 1 }, { "F7", 1 }, { "F8", 1 }, { "", 0.25 }, { "F9", 1 }, { "F10", 1 },
        { "F11", 1 }, { "F12", 1 } });
    row({ { "`", 1 }, { "1", 1 }, { "2", 1 }, { "3", 1 }, { "4", 1 }, { "5", 1 }, { "6", 1 }, { "7", 1 },
        { "8", 1 }, { "9", 1 }, { "0", 1 }, { "-", 1 }, { "=", 1 }, { "Backspace", 2 } });
    row({ { "Tab", 1.5 }, { "Q", 1 }, { "W", 1 }, { "E", 1 }, { "R", 1 }, { "T", 1 }, { "Y", 1 },
        { "U", 1 }, { "I", 1 }, { "O", 1 }, { "P", 1 }, { "[", 1 }, { "]", 1 }, { "\\", 1.5 } });
    row({ { "", 1.75 }, { "A", 1 }, { "S", 1 }, { "D", 1 }, { "F", 1 }, { "G", 1 }, { "H", 1 },
        { "J", 1 }, { "K", 1 }, { "L", 1 }, { ";", 1 }, { "'", 1 }, { "Return", 2.25 } });
    row({ { "Shift", 2.25 }, { "Z", 1 }, { "X", 1 }, { "C", 1 }, { "V", 1 }, { "B", 1 }, { "N", 1 },
        { "M", 1 }, { ",", 1 }, { ".", 1 }, { "/", 1 }, { "Up", 1 }, { "Del", 1 } });
    row({ { "Ctrl", 1.5 }, { "Alt", 1.5 }, { "Space", 6 }, { "Home", 1 }, { "End", 1 }, { "Left", 1 },
        { "Down", 1 }, { "Right", 1 } });
}

void KeyboardView::setModifiers(Qt::KeyboardModifiers modifiers)
{
    modifiers &= Qt::ControlModifier | Qt::ShiftModifier | Qt::AltModifier;
    if (modifiers == m_modifiers)
        return;
    m_modifiers = modifiers;
    update();
}

QStringList KeyboardView::commandsOn(const QString &keyName) const
{
    const QKeySequence plain(keyName, QKeySequence::PortableText);
    if (plain.isEmpty())
        return {};
    const QKeySequence wanted(QKeyCombination(m_modifiers, plain[0].key()));
    QStringList out;
    for (const ActionManager::Info &info : ActionManager::instance()->all())
        if (info.action && info.action->shortcuts().contains(wanted))
            out << info.id;
    return out;
}

QRectF KeyboardView::place(const QRectF &u) const
{
    const double w = width() / kWide, h = height() / kHigh;
    return QRectF(u.x() * w, u.y() * h, u.width() * w, u.height() * h).adjusted(1.5, 1.5, -1.5, -1.5);
}

QRectF KeyboardView::keyRect(const QString &keyName) const
{
    for (const Key &k : m_keys)
        if (k.name == keyName)
            return place(k.unit);
    return {};
}

int KeyboardView::at(const QPointF &pos) const
{
    for (int i = 0; i < m_keys.size(); ++i)
        if (place(m_keys[i].unit).contains(pos))
            return i;
    return -1;
}

QSize KeyboardView::sizeHint() const
{
    return QSize(kit::px(600), kit::px(230));
}

QSize KeyboardView::minimumSizeHint() const
{
    return QSize(kit::px(420), kit::px(210));
}

bool KeyboardView::event(QEvent *event)
{
    if (event->type() == QEvent::ToolTip) {
        auto *help = static_cast<QHelpEvent *>(event);
        const int i = at(help->pos());
        QStringList lines;
        if (i >= 0)
            for (const QString &id : commandsOn(m_keys[i].name))
                lines << commandText(id);
        if (lines.isEmpty())
            QToolTip::hideText();
        else
            QToolTip::showText(help->globalPos(), lines.join(QLatin1Char('\n')), this);
        return true;
    }
    return QWidget::event(event);
}

void KeyboardView::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const ThemeColors &c = Theme::colors();
    QFont nameFont = font(), textFont = font();
    nameFont.setBold(true);
    textFont.setPointSizeF(std::max(6.5, font().pointSizeF() * 0.8));
    for (const Key &k : m_keys) {
        const QRectF r = place(k.unit);
        const Qt::KeyboardModifier mod = modifierOf(k.name);
        const bool held = mod != Qt::NoModifier && m_modifiers.testFlag(mod);
        const QStringList commands = mod == Qt::NoModifier ? commandsOn(k.name) : QStringList();
        p.setPen(QPen(c.border, 1)); // Keys stay visible on the light theme too
        p.setBrush(held ? kit::selected() : commands.isEmpty() ? kit::track() : kit::hover());
        p.drawRoundedRect(r, kit::px(4), kit::px(4));
        const QRectF inner = r.adjusted(kit::px(3), kit::px(1), -kit::px(3), -kit::px(1));
        p.setFont(nameFont);
        kit::drawLabel(p, inner, k.name, held ? kit::rowText(true) : commands.isEmpty() ? c.textDim : c.text,
            Qt::AlignLeft | Qt::AlignTop);
        if (commands.isEmpty())
            continue;
        QString text = commandText(commands.first());
        if (commands.size() > 1)
            text = QStringLiteral("+%1 %2").arg(commands.size() - 1).arg(text);
        p.setFont(textFont);
        kit::drawLabel(p, inner, text, c.accent, Qt::AlignLeft | Qt::AlignBottom);
    }
}

void KeyboardView::mousePressEvent(QMouseEvent *event)
{
    const int i = at(event->position());
    if (i < 0)
        return;
    if (const Qt::KeyboardModifier mod = modifierOf(m_keys[i].name); mod != Qt::NoModifier) {
        setModifiers(m_modifiers ^ mod);
        return;
    }
    if (const QStringList commands = commandsOn(m_keys[i].name); !commands.isEmpty())
        emit keyClicked(commands.first());
}

void KeyboardView::keyPressEvent(QKeyEvent *event)
{
    const int key = event->key();
    if (key == Qt::Key_Control || key == Qt::Key_Shift || key == Qt::Key_Alt) {
        setModifiers(m_modifiers
            | (key == Qt::Key_Control       ? Qt::ControlModifier
                    : key == Qt::Key_Shift ? Qt::ShiftModifier
                                           : Qt::AltModifier));
        return;
    }
    QWidget::keyPressEvent(event);
}

void KeyboardView::keyReleaseEvent(QKeyEvent *event)
{
    const int key = event->key();
    if (key == Qt::Key_Control)
        setModifiers(m_modifiers & ~Qt::ControlModifier);
    else if (key == Qt::Key_Shift)
        setModifiers(m_modifiers & ~Qt::ShiftModifier);
    else if (key == Qt::Key_Alt)
        setModifiers(m_modifiers & ~Qt::AltModifier);
    else
        QWidget::keyReleaseEvent(event);
}

} // namespace wp
