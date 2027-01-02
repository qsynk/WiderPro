#include "panels/quick/QuickPanel.h"

#include "app/ActionManager.h"
#include "app/Preferences.h"
#include "panels/PanelRegistry.h"
#include "widgets/kit/Kit.h"
#include "widgets/kit/Panel.h"

#include <QAbstractButton>
#include <QGridLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QPainter>
#include <QScrollArea>
#include <QVBoxLayout>

#include <algorithm>

namespace wp {

namespace {
    const char *const kKey = "interface/favourites";

    QString plainText(const QAction *a)
    {
        QString text = a->text();
        text.remove(QLatin1Char('&'));
        if (text.endsWith(QLatin1String("...")))
            text.chop(3);
        else if (text.endsWith(QChar(0x2026)))
            text.chop(1);
        return text;
    }

    // The first letters of the first two words, for a command without an icon.
    QString initials(const QString &name)
    {
        QString out;
        for (const QString &word : name.split(QLatin1Char(' '), Qt::SkipEmptyParts))
            if (out.size() < 2)
                out += word.left(1).toUpper();
        return out;
    }

    // One chosen command: its icon (or first letters) over its name.
    class Cell final : public QAbstractButton {
    public:
        Cell(QAction *action, QWidget *parent)
            : QAbstractButton(parent)
            , m_action(action)
        {
            setFocusPolicy(Qt::TabFocus);
            const QString keys = action->shortcut().toString(QKeySequence::NativeText);
            setToolTip(keys.isEmpty() ? plainText(action)
                                      : QStringLiteral("%1  (%2)").arg(plainText(action), keys));
            connect(action, &QAction::changed, this, qOverload<>(&QWidget::update));
        }
        QSize sizeHint() const override { return { kit::px(70), kit::px(62) }; }

    protected:
        void paintEvent(QPaintEvent *) override
        {
            if (!m_action)
                return;
            QPainter p(this);
            p.setRenderHint(QPainter::Antialiasing);
            const bool on = m_action->isCheckable() && m_action->isChecked();
            if (on || underMouse() || isDown() || hasFocus()) {
                p.setPen(Qt::NoPen);
                p.setBrush(on ? kit::selected() : kit::hover());
                p.drawRoundedRect(QRectF(rect()).adjusted(1, 1, -1, -1), kit::px(7), kit::px(7));
            }
            p.setOpacity(m_action->isEnabled() ? 1.0 : 0.4);
            p.setPen(palette().color(QPalette::WindowText));
            const int side = kit::iconSize();
            const QRect iconRect((width() - side) / 2, kit::px(8), side, side);
            if (!m_action->icon().isNull()) {
                m_action->icon().paint(&p, iconRect);
            } else {
                QFont bold = font();
                bold.setBold(true);
                p.setFont(bold);
                p.drawText(iconRect.adjusted(-side, 0, side, 0), Qt::AlignCenter,
                    initials(plainText(m_action)));
                p.setFont(font());
            }
            QFont small = font();
            small.setPointSizeF(small.pointSizeF() * 0.85);
            p.setFont(small);
            const QRect textRect(3, iconRect.bottom() + kit::px(5), width() - 6,
                height() - iconRect.bottom() - kit::px(6));
            const QFontMetrics fm(small);
            p.drawText(textRect, Qt::AlignHCenter | Qt::AlignTop,
                fm.elidedText(plainText(m_action), Qt::ElideRight, textRect.width()));
        }

    private:
        QPointer<QAction> m_action;
    };

} // namespace

QStringList QuickPanel::favourites()
{
    return Preferences::instance()
        ->value(QString::fromLatin1(kKey), QString())
        .toString()
        .split(QLatin1Char(','), Qt::SkipEmptyParts);
}

void QuickPanel::setFavourites(const QStringList &ids)
{
    Preferences::instance()->setValue(QString::fromLatin1(kKey), ids.join(QLatin1Char(',')));
}

QuickPanel::QuickPanel(QWidget *parent)
    : QWidget(parent)
{
    auto *column = new QVBoxLayout(this);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(0);
    auto *bar = new kit::PanelBar(this);
    bar->add(QStringLiteral("actions/add"), tr("Add a command or tool"), [this] { openChooser(); });
    column->addWidget(bar);

    m_empty = new QLabel(tr("Press + to keep the commands and tools you use most here."), this);
    m_empty->setWordWrap(true);
    m_empty->setProperty("dim", true);
    m_empty->setContentsMargins(kit::px(10), kit::px(6), kit::px(10), 0);
    column->addWidget(m_empty);

    auto *scroll = new QScrollArea(this);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_grid = new QWidget(scroll);
    m_cells = new QGridLayout(m_grid);
    m_cells->setContentsMargins(kit::px(4), kit::px(2), kit::px(4), kit::px(4));
    m_cells->setSpacing(kit::px(2));
    m_cells->setAlignment(Qt::AlignTop);
    scroll->setWidget(m_grid);
    column->addWidget(scroll, 1);

    connect(Preferences::instance(), &Preferences::changed, this, [this] {
        if (favourites() != m_shown)
            rebuild();
    });
    rebuild();
}

void QuickPanel::rebuild()
{
    m_shown = favourites();
    m_built.clear();
    while (QLayoutItem *item = m_cells->takeAt(0)) {
        if (QWidget *w = item->widget()) {
            w->hide();
            w->deleteLater();
        }
        delete item;
    }
    for (const QString &id : std::as_const(m_shown)) {
        QAction *action = ActionManager::instance()->action(id);
        if (!action)
            continue; // Of another version: kept in the list, not shown
        auto *cell = new Cell(action, m_grid);
        m_built << cell;
        cell->setObjectName(id);
        connect(cell, &QAbstractButton::clicked, action, [action] {
            if (action->isEnabled())
                action->trigger();
        });
        cell->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(cell, &QWidget::customContextMenuRequested, this, [this, id, cell](const QPoint &at) {
            QMenu menu(this);
            const auto move = [id](int by) {
                QStringList all = favourites();
                const int from = int(all.indexOf(id));
                if (from >= 0 && from + by >= 0 && from + by < all.size())
                    all.move(from, from + by);
                setFavourites(all);
            };
            menu.addAction(tr("Move Earlier"), this, [move] { move(-1); });
            menu.addAction(tr("Move Later"), this, [move] { move(1); });
            menu.addAction(tr("Remove"), this, [id] {
                QStringList all = favourites();
                all.removeAll(id);
                setFavourites(all);
            });
            menu.exec(cell->mapToGlobal(at));
        });
    }
    m_empty->setVisible(m_shown.isEmpty());
    m_columns = 0;
    arrange();
}

void QuickPanel::arrange()
{
    const int columns = std::max(1, (width() - kit::px(8)) / kit::px(72));
    if (columns == m_columns)
        return;
    m_columns = columns;
    while (QLayoutItem *item = m_cells->takeAt(0))
        delete item;
    for (int i = 0; i < m_built.size(); ++i)
        m_cells->addWidget(m_built[i], i / columns, i % columns);
}

void QuickPanel::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    arrange();
}

void QuickPanel::openChooser()
{
    auto *card = new kit::Card(window());
    auto *content = new QWidget;
    auto *v = new QVBoxLayout(content);
    v->setContentsMargins(kit::px(8), kit::px(8), kit::px(8), kit::px(8));
    auto *search = new QLineEdit(content);
    search->setPlaceholderText(tr("Search"));
    auto *list = new QListWidget(content);
    list->setFrameShape(QFrame::NoFrame);
    list->setMinimumSize(kit::px(260), kit::px(320));
    v->addWidget(search);
    v->addWidget(list);

    const QStringList have = favourites();
    for (const ActionManager::Info &info : ActionManager::instance()->all()) {
        if (!info.action || info.action->text().isEmpty() || have.contains(info.id))
            continue;
        auto *item = new QListWidgetItem(info.action->icon(),
            QStringLiteral("%1  \u2014  %2").arg(plainText(info.action), info.category), list);
        item->setData(Qt::UserRole, info.id);
    }
    list->sortItems();
    connect(search, &QLineEdit::textChanged, list, [list](const QString &text) {
        for (int i = 0; i < list->count(); ++i)
            list->item(i)->setHidden(!list->item(i)->text().contains(text, Qt::CaseInsensitive));
    });
    const auto add = [list](QListWidgetItem *item) {
        if (!item)
            return;
        QStringList all = favourites();
        all << item->data(Qt::UserRole).toString();
        setFavourites(all);
        delete item; // The card stays, for the next one
    };
    connect(list, &QListWidget::itemClicked, list, add);
    connect(search, &QLineEdit::returnPressed, list, [list, add] {
        for (int i = 0; i < list->count(); ++i)
            if (!list->item(i)->isHidden()) {
                add(list->item(i));
                return;
            }
    });
    card->setContent(content);
    card->openAt(this, Qt::LeftEdge);
    connect(card, &kit::Card::closed, card, &QObject::deleteLater);
    search->setFocus();
}

} // namespace wp

WP_REGISTER_PANEL({ "quick", QT_TRANSLATE_NOOP("wp::Panels", "Quick Access"), Qt::RightDockWidgetArea,
    false, 60, "quick", [](const wp::AppContext &, QWidget *parent) -> QWidget * {
        return new wp::QuickPanel(parent);
    } })
