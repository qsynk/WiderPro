#include "agent/Windows.h"

#include "widgets/kit/Kit.h"
#include "widgets/kit/Panel.h"

#include <QAbstractButton>
#include <QAbstractSlider>
#include <QApplication>
#include <QComboBox>
#include <QDateTimeEdit>
#include <QDialog>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QMenu>
#include <QPlainTextEdit>
#include <QPointer>
#include <QSpinBox>
#include <QTextDocument>
#include <QTextEdit>
#include <QTimer>

#include <algorithm>

namespace wp::agent {

namespace {

    QString plain(QString text)
    {
        if (Qt::mightBeRichText(text)) {
            QTextDocument d;
            d.setHtml(text);
            text = d.toPlainText();
        }
        text.replace(QLatin1String("&&"), QLatin1String("\x01"));
        text.remove(QLatin1Char('&'));
        text.replace(QLatin1Char('\x01'), QLatin1Char('&'));
        return text.simplified();
    }

    // Fields and buttons in reading order.
    QList<QWidget *> controls(QWidget *window)
    {
        QList<QWidget *> out;
        for (QWidget *w : window->findChildren<QWidget *>()) {
            // A card lies inside the window that it belongs to.
            if (!w->isVisibleTo(window) || !w->isEnabled() || w->window() != window->window())
                continue;
            // The parts of a field that count for it.
            if (qobject_cast<QAbstractSpinBox *>(w->parentWidget()) || qobject_cast<QComboBox *>(w->parentWidget()))
                continue;
            if (qobject_cast<QAbstractButton *>(w) || qobject_cast<QLineEdit *>(w) || qobject_cast<QAbstractSpinBox *>(w)
                || qobject_cast<QComboBox *>(w) || qobject_cast<QAbstractSlider *>(w) || qobject_cast<QPlainTextEdit *>(w)
                || qobject_cast<QTextEdit *>(w) || qobject_cast<QListView *>(w) || qobject_cast<kit::SliderBar *>(w)
                || qobject_cast<kit::PillRow *>(w) || qobject_cast<kit::Chips *>(w))
                out << w;
        }
        std::stable_sort(out.begin(), out.end(), [window](QWidget *a, QWidget *b) {
            const QPoint p = a->mapTo(window, QPoint()), q = b->mapTo(window, QPoint());
            return std::abs(p.y() - q.y()) > 8 ? p.y() < q.y() : p.x() < q.x();
        });
        return out;
    }

    // What the field is called: its buddy, or the label before it.
    QString nameOf(QWidget *w, QWidget *window)
    {
        if (const auto *b = qobject_cast<QAbstractButton *>(w))
            return plain(b->text().isEmpty() ? b->toolTip() : b->text());
        if (const auto *s = qobject_cast<kit::SliderBar *>(w); s && !s->label().isEmpty())
            return plain(s->label());
        if (!w->accessibleName().isEmpty())
            return plain(w->accessibleName());
        QString best;
        int distance = 400;
        for (const QLabel *l : window->findChildren<QLabel *>()) {
            if (l->text().isEmpty() || !l->isVisibleTo(window))
                continue;
            if (l->buddy() == w)
                return plain(l->text());
            const QRect a(l->mapTo(window, QPoint()), l->size()), b(w->mapTo(window, QPoint()), w->size());
            const bool before = a.right() <= b.left() + 4 && std::abs(a.center().y() - b.center().y()) < 16;
            const bool above = a.bottom() <= b.top() + 4 && std::abs(a.left() - b.left()) < 40;
            const int d = before ? b.left() - a.right() : above ? 100 + b.top() - a.bottom() : 999;
            if (d < distance) {
                distance = d;
                best = plain(l->text());
            }
        }
        return best.isEmpty() ? plain(w->toolTip()) : best;
    }

    QString describe(QWidget *w, QWidget *window)
    {
        const QString name = nameOf(w, window).left(60);
        if (const auto *b = qobject_cast<QAbstractButton *>(w))
            return b->isCheckable() ? QStringLiteral("[%1] %2").arg(b->isChecked() ? QLatin1String("x") : QLatin1String(" "), name)
                                    : QStringLiteral("button %1").arg(name);
        QString value;
        if (const auto *e = qobject_cast<QLineEdit *>(w))
            value = e->echoMode() == QLineEdit::Normal ? e->text().left(80) : QStringLiteral("(hidden)");
        else if (const auto *s = qobject_cast<QSpinBox *>(w))
            value = QStringLiteral("%1 (%2..%3)").arg(s->value()).arg(s->minimum()).arg(s->maximum());
        else if (const auto *d = qobject_cast<QDoubleSpinBox *>(w))
            value = QStringLiteral("%1 (%2..%3)").arg(d->value()).arg(d->minimum()).arg(d->maximum());
        else if (const auto *c = qobject_cast<QComboBox *>(w)) {
            QStringList items;
            for (int i = 0; i < std::min(c->count(), 20); ++i)
                items << c->itemText(i);
            value = QStringLiteral("%1 {%2}").arg(c->currentText(), items.join(QLatin1Char('|')));
        } else if (const auto *s = qobject_cast<QAbstractSlider *>(w))
            value = QStringLiteral("%1 (%2..%3)").arg(s->value()).arg(s->minimum()).arg(s->maximum());
        else if (const auto *b = qobject_cast<kit::SliderBar *>(w))
            value = QStringLiteral("%1 (%2..%3)%4").arg(b->value()).arg(b->minimum()).arg(b->maximum()).arg(b->suffix());
        else if (const auto *p = qobject_cast<kit::PillRow *>(w)) {
            QStringList items;
            for (int i = 0; i < p->count(); ++i)
                items << p->text(i);
            value = QStringLiteral("%1 {%2}").arg(p->text(p->current()), items.join(QLatin1Char('|')));
        } else if (const auto *c = qobject_cast<kit::Chips *>(w)) {
            QStringList items;
            QString now;
            for (const auto &item : c->items()) {
                items << item.text;
                if (item.id == c->current())
                    now = item.text;
            }
            value = QStringLiteral("%1 {%2}").arg(now, items.join(QLatin1Char('|')));
        } else if (const auto *t = qobject_cast<QPlainTextEdit *>(w))
            value = t->toPlainText().left(120);
        else if (const auto *l = qobject_cast<QListView *>(w)) {
            QStringList items;
            for (int i = 0; l->model() && i < std::min(l->model()->rowCount(l->rootIndex()), 20); ++i)
                items << l->model()->index(i, 0, l->rootIndex()).data().toString();
            value = QStringLiteral("list {%1}").arg(items.join(QLatin1Char('|')));
        }
        return QStringLiteral("%1 = %2").arg(name, value);
    }

    QString listing(QWidget *window)
    {
        QStringList out;
        if (auto *menu = qobject_cast<QMenu *>(window)) {
            out << QStringLiteral("menu");
            int n = 0;
            for (const QAction *a : menu->actions())
                if (!a->isSeparator() && a->isVisible() && ++n)
                    out << QStringLiteral("%1 %2%3").arg(n).arg(plain(a->text()), a->isEnabled() ? QString() : QStringLiteral(" (off)"));
            return out.join(QLatin1Char('\n'));
        }
        out << QStringLiteral("window \"%1\"").arg(plain(window->windowTitle()).left(80));
        QStringList said;
        for (const QLabel *l : window->findChildren<QLabel *>())
            if (l->isVisibleTo(window) && plain(l->text()).size() > 24 && said.size() < 4)
                said << plain(l->text()).left(300);
        out << said;
        const auto all = controls(window);
        for (qsizetype i = 0; i < all.size() && i < 60; ++i)
            out << QStringLiteral("%1 %2").arg(i + 1).arg(describe(all[i], window));
        return out.join(QLatin1Char('\n'));
    }

    // Pressed after the answer is sent: what it opens may not return at once.
    void pressLater(QAbstractButton *button)
    {
        QTimer::singleShot(0, button, &QAbstractButton::click);
    }

    Reply set(QWidget *w, const QString &value, QWidget *window)
    {
        bool ok = true;
        if (auto *b = qobject_cast<QAbstractButton *>(w)) {
            if (b->isCheckable() && !value.isEmpty()) {
                const bool on = value == QLatin1String("1") || value == QLatin1String("on") || value == QLatin1String("x");
                if (on != b->isChecked())
                    b->click();
            } else {
                pressLater(b);
            }
            return { QStringLiteral("ok") };
        }
        if (auto *e = qobject_cast<QLineEdit *>(w)) {
            if (e->isReadOnly())
                return { QStringLiteral("this field cannot be changed"), true };
            e->setText(value);
            emit e->textEdited(value);
            emit e->editingFinished();
        } else if (auto *s = qobject_cast<QSpinBox *>(w)) {
            const int n = value.toInt(&ok);
            if (ok &= n >= s->minimum() && n <= s->maximum(); ok)
                s->setValue(n);
        } else if (auto *d = qobject_cast<QDoubleSpinBox *>(w)) {
            const double n = value.toDouble(&ok);
            if (ok &= n >= d->minimum() && n <= d->maximum(); ok)
                d->setValue(n);
        } else if (auto *c = qobject_cast<QComboBox *>(w)) {
            int i = c->findText(value, Qt::MatchFixedString);
            if (i < 0)
                i = c->isEditable() ? -1 : value.toInt(&ok) - 1;
            if (c->isEditable() && i < 0)
                c->setEditText(value);
            else if (ok &= i >= 0 && i < c->count(); ok)
                c->setCurrentIndex(i);
        } else if (auto *s = qobject_cast<QAbstractSlider *>(w)) {
            const int n = value.toInt(&ok);
            if (ok)
                s->setValue(n);
        } else if (auto *b = qobject_cast<kit::SliderBar *>(w)) {
            const double n = value.toDouble(&ok);
            if (ok &= n >= b->minimum() && n <= b->maximum(); ok) {
                b->setValue(n);
                emit b->valueChanged(b->value());
                emit b->editingFinished();
            }
        } else if (auto *p = qobject_cast<kit::PillRow *>(w)) {
            int i = value.toInt(&ok) - 1;
            for (int k = 0; k < p->count(); ++k)
                if (p->text(k).compare(value, Qt::CaseInsensitive) == 0)
                    i = k;
            if (ok = i >= 0 && i < p->count() && p->isItemEnabled(i); ok) {
                p->setCurrent(i);
                emit p->picked(i);
            }
        } else if (auto *c = qobject_cast<kit::Chips *>(w)) {
            ok = false;
            for (const auto &item : c->items())
                if (item.text.compare(value, Qt::CaseInsensitive) == 0) {
                    const QString id = item.id;
                    c->setCurrent(id);
                    emit c->picked(id);
                    ok = true;
                    break;
                }
        } else if (auto *t = qobject_cast<QPlainTextEdit *>(w)) {
            t->setPlainText(QString(value).replace(QLatin1String("\\n"), QLatin1String("\n")));
        } else if (auto *l = qobject_cast<QListView *>(w)) {
            ok = false;
            for (int i = 0; l->model() && i < l->model()->rowCount(l->rootIndex()); ++i) {
                const QModelIndex at = l->model()->index(i, 0, l->rootIndex());
                if (at.data().toString().compare(value, Qt::CaseInsensitive) == 0 || QString::number(i + 1) == value) {
                    l->setCurrentIndex(at);
                    emit l->clicked(at);
                    ok = true;
                    break;
                }
            }
        }
        return ok ? Reply { QStringLiteral("ok ") + describe(w, window) }
                  : Reply { QStringLiteral("\"%1\" does not fit: %2").arg(value.left(40), describe(w, window)), true };
    }

} // namespace

QWidget *openWindow()
{
    if (QWidget *w = QApplication::activePopupWidget(); w && qobject_cast<QMenu *>(w))
        return w;
    if (QWidget *w = QApplication::activeModalWidget())
        return w;
    for (QWidget *w : QApplication::topLevelWidgets())
        if (w->isVisible() && qobject_cast<QDialog *>(w) && !isForPersonOnly(w))
            return w;
    for (QWidget *w : QApplication::topLevelWidgets())
        if (w->isVisible())
            for (auto *card : w->findChildren<kit::Card *>())
                if (card->isVisible() && !isForPersonOnly(card))
                    return card;
    return nullptr;
}

bool isForPersonOnly(const QWidget *window)
{
    return window && window->property("wpPersonOnly").toBool();
}

Reply operateWindow(const QString &rest)
{
    QWidget *window = openWindow();
    if (!window)
        return { QStringLiteral("no window is open"), !rest.isEmpty() };
    if (isForPersonOnly(window))
        return { QStringLiteral("the window \"%1\" is for the user alone. Ask them to answer it").arg(window->windowTitle()), true };
    if (rest.isEmpty())
        return { listing(window) };
    const QString first = rest.section(QLatin1Char(' '), 0, 0), value = rest.section(QLatin1Char(' '), 1);
    if (first == QLatin1String("close")) {
        QTimer::singleShot(0, window, [window]() {
            if (auto *d = qobject_cast<QDialog *>(window))
                d->reject();
            else if (auto *card = qobject_cast<kit::Card *>(window))
                card->dismiss();
            else
                window->close();
        });
        return { QStringLiteral("ok") };
    }
    if (first == QLatin1String("file")) {
        auto *d = qobject_cast<QFileDialog *>(window);
        if (!d || value.isEmpty())
            return { QStringLiteral("win file PATH is for a file dialog"), true };
        // It compares with what it shows, so it has to be in that folder.
        d->setDirectory(QFileInfo(value).absolutePath());
        d->selectFile(value);
        if (auto *e = d->findChild<QLineEdit *>(QStringLiteral("fileNameEdit")))
            e->setText(value);
        QTimer::singleShot(0, d, [d]() { QMetaObject::invokeMethod(d, "accept"); });
        return { QStringLiteral("ok") };
    }
    bool isNumber = false;
    const int n = first.toInt(&isNumber);
    if (auto *menu = qobject_cast<QMenu *>(window)) {
        int i = 0;
        for (QAction *a : menu->actions())
            if (!a->isSeparator() && a->isVisible() && ++i
                && (isNumber ? i == n : plain(a->text()).compare(rest, Qt::CaseInsensitive) == 0) && a->isEnabled()) {
                QTimer::singleShot(0, menu, [menu, a = QPointer<QAction>(a)]() {
                    menu->close();
                    if (a)
                        a->trigger();
                });
                return { QStringLiteral("ok") };
            }
        return { QStringLiteral("no such entry"), true };
    }
    const auto all = controls(window);
    if (isNumber)
        return n >= 1 && n <= all.size() ? set(all[n - 1], value, window)
                                         : Reply { QStringLiteral("1..%1").arg(all.size()), true };
    for (QWidget *w : all)
        if (auto *b = qobject_cast<QAbstractButton *>(w); b && nameOf(b, window).compare(rest, Qt::CaseInsensitive) == 0)
            return set(b, {}, window);
    return { QStringLiteral("no button \"%1\". win lists them").arg(rest.left(40)), true };
}

void withOwnDialogs(const std::function<void()> &action)
{
    // The dialogs of the system cannot be looked into.
    const bool before = QCoreApplication::testAttribute(Qt::AA_DontUseNativeDialogs);
    QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs, true);
    action();
    QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs, before);
}

} // namespace wp::agent
