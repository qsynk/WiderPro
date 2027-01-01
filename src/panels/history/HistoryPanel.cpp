#include "panels/history/HistoryPanel.h"

#include "app/Theme.h"
#include "canvas/CanvasView.h"
#include "core/Document.h"
#include "core/UndoCost.h"
#include "tools/Tool.h"
#include "tools/ToolManager.h"
#include "widgets/KeyUtil.h"
#include "widgets/kit/Panel.h"

#include <QEvent>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QLocale>
#include <QMessageBox>
#include <QPainter>
#include <QStyledItemDelegate>
#include <QUndoStack>
#include <QVBoxLayout>

#include <algorithm>

namespace wp {

namespace {

enum { IndexRole = Qt::UserRole, LabelRole, FutureRole };

QString sizeText(qint64 bytes)
{
    return QLocale().formattedDataSize(bytes, 1, QLocale::DataSizeTraditionalFormat);
}

qint64 bytesOf(const QUndoCommand *c)
{
    if (!c)
        return 0;
    qint64 total = 0;
    if (const auto *cost = dynamic_cast<const UndoCost *>(c))
        total = cost->undoBytes();
    for (int i = 0; i < c->childCount(); ++i)
        total += bytesOf(c->child(i));
    return total;
}

// A step: its name, on the right when and how large. Steps that were taken
// back are dimmed but can still be clicked.
class StepDelegate : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    QSize sizeHint(const QStyleOptionViewItem &, const QModelIndex &) const override
    {
        return { kit::px(100), kit::rowHeight() };
    }

    void paint(QPainter *p, const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        p->save();
        p->setRenderHint(QPainter::Antialiasing);
        const bool on = option.state & QStyle::State_Selected;
        const QRectF r = QRectF(option.rect).adjusted(kit::px(3), 0.5, -kit::px(3), -0.5);
        kit::drawRow(*p, r, on, option.state & QStyle::State_MouseOver);
        QRectF inside = r.adjusted(kit::px(8), 0, -kit::px(8), 0);
        const QColor dim = Theme::colors().textDim;
        const QString note = index.data(kit::RowDelegate::NoteRole).toString();
        if (!note.isEmpty()) {
            const double w = std::min<double>(
                p->fontMetrics().horizontalAdvance(note) + 2.0, inside.width() * 0.55);
            kit::drawLabel(*p, QRectF(inside.right() - w, inside.top(), w, inside.height()), note,
                dim, Qt::AlignRight | Qt::AlignVCenter);
            inside.setRight(inside.right() - w - kit::px(8));
        }
        kit::drawLabel(*p, inside, index.data(Qt::DisplayRole).toString(),
            index.data(FutureRole).toBool() ? dim : kit::rowText(on));
        p->restore();
    }
};

} // namespace

HistoryPanel::HistoryPanel(const AppContext &ctx, QWidget *parent)
    : QWidget(parent)
    , m_ctx(ctx)
{
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    m_bar = new kit::PanelBar(this);
    auto step = [this](int by) {
        return [this, by]() {
            if (m_ctx.doc)
                jumpToIndex(m_ctx.doc->undoStack()->index() + by);
        };
    };
    m_undoBtn = m_bar->add(QStringLiteral("actions/undo"), tr("Undo one step"), step(-1));
    m_redoBtn = m_bar->add(QStringLiteral("actions/redo"), tr("Redo one step"), step(1));
    m_bar->addSearch(tr("Search the history"), [this](const QString &) { applyFilter(); });
    m_clearBtn = m_bar->addRight(QStringLiteral("actions/delete"),
        tr("Clear the history\nThe picture stays; the steps cannot be taken back any more."),
        [this]() { askToClear(); });
    m_clearBtn->setObjectName(QStringLiteral("historyClear"));
    filterEdit()->installEventFilter(this);
    root->addWidget(m_bar);

    m_list = new QListWidget(this);
    kit::makeFlat(m_list);
    m_list->setItemDelegate(new StepDelegate(m_list));
    m_list->setMouseTracking(true);
    m_list->setSelectionMode(QAbstractItemView::SingleSelection);
    m_list->setUniformItemSizes(true);
    m_list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_list->installEventFilter(this);
    root->addWidget(m_list, 1);

    m_statusLabel = new QLabel(this);
    m_statusLabel->setObjectName(QStringLiteral("historyStatus"));
    m_statusLabel->setContentsMargins(kit::px(10), kit::px(4), kit::px(10), kit::px(4));
    QPalette dim = m_statusLabel->palette();
    dim.setColor(QPalette::WindowText, Theme::colors().textDim);
    m_statusLabel->setPalette(dim);
    root->addWidget(m_statusLabel);

    const auto go = [this](QListWidgetItem *item) {
        if (item)
            jumpToIndex(item->data(IndexRole).toInt());
    };
    connect(m_list, &QListWidget::itemClicked, this, go);
    connect(m_list, &QListWidget::itemActivated, this, go);

    if (m_ctx.doc) {
        QUndoStack *stack = m_ctx.doc->undoStack();
        connect(stack, &QUndoStack::indexChanged, this, [this](int) { rebuild(); });
        connect(stack, &QUndoStack::cleanChanged, this, [this](bool) { rebuild(); });
        connect(m_ctx.doc, &Document::documentReset, this, [this]() {
            m_times.clear();
            rebuild();
        });
    }

    connect(ThemeNotifier::instance(), &ThemeNotifier::themeChanged, this, [this]() {
        QPalette p = m_statusLabel->palette();
        p.setColor(QPalette::WindowText, Theme::colors().textDim);
        m_statusLabel->setPalette(p);
    });

    rebuild();
}

QLineEdit *HistoryPanel::filterEdit() const
{
    return m_bar->findChild<QLineEdit *>();
}

int HistoryPanel::entryCount() const
{
    return m_list->count();
}

int HistoryPanel::currentStepIndex() const
{
    return m_ctx.doc ? m_ctx.doc->undoStack()->index() : 0;
}

void HistoryPanel::jumpToIndex(int targetIndex)
{
    if (!m_ctx.doc)
        return;
    QUndoStack *stack = m_ctx.doc->undoStack();
    const int clamped = std::clamp(targetIndex, 0, stack->count());
    if (clamped == stack->index())
        return;
    if (m_ctx.tools) {
        if (Tool *t = m_ctx.tools->currentTool())
            t->cancel();
    }
    stack->setIndex(clamped);
    if (m_ctx.canvas)
        m_ctx.canvas->update();
}

void HistoryPanel::setFilterText(const QString &text)
{
    m_bar->setSearchOpen(!text.isEmpty());
    filterEdit()->setText(text);
}

void HistoryPanel::clearHistory()
{
    if (!m_ctx.doc)
        return;
    QUndoStack *stack = m_ctx.doc->undoStack();
    if (m_ctx.tools) {
        if (Tool *t = m_ctx.tools->currentTool())
            t->cancel();
    }
    // Unsaved work must still count as unsaved without its steps.
    const bool clean = stack->isClean();
    m_times.clear();
    stack->clear();
    if (!clean)
        stack->resetClean();
    rebuild();
}

void HistoryPanel::askToClear()
{
    if (QMessageBox::question(this, tr("Clear history"),
            tr("Forget all undo steps? The picture stays as it is."),
            QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel)
        == QMessageBox::Yes)
        clearHistory();
}

bool HistoryPanel::eventFilter(QObject *watched, QEvent *event)
{
    if (event->type() == QEvent::ShortcutOverride) {
        auto *ke = static_cast<QKeyEvent *>(event);
        if (watched == filterEdit() && isPlainKey(ke)) {
            event->accept();
            return true;
        }
        if (watched == m_list && isPlainKey(ke)) {
            switch (ke->key()) {
            case Qt::Key_Up:
            case Qt::Key_Down:
            case Qt::Key_Home:
            case Qt::Key_End:
            case Qt::Key_Return:
            case Qt::Key_Enter:
                event->accept();
                return true;
            default:
                break;
            }
        }
    }
    return QWidget::eventFilter(watched, event);
}

void HistoryPanel::rebuild()
{
    m_list->clear();
    if (!m_ctx.doc) {
        updateFooter();
        return;
    }

    QUndoStack *stack = m_ctx.doc->undoStack();
    const int count = stack->count();
    const int current = stack->index();
    const int clean = stack->cleanIndex();
    const QTime now = QTime::currentTime();
    QHash<const QUndoCommand *, QTime> times; // Only commands still there

    for (int i = 0; i <= count; ++i) {
        const QUndoCommand *command = i ? stack->command(i - 1) : nullptr;
        QString label = i == 0 ? tr("Start") : stack->text(i - 1);
        if (label.isEmpty())
            label = tr("Edit %1").arg(i);

        QStringList note;
        if (i == clean)
            note << tr("Saved");
        if (command) {
            const QTime at = m_times.value(command, now);
            times.insert(command, at);
            note << at.toString(QStringLiteral("HH:mm"));
            if (const qint64 bytes = bytesOf(command); bytes > 0)
                note << sizeText(bytes);
        }

        auto *item = new QListWidgetItem(
            i == 0 ? label : QStringLiteral("%1. %2").arg(i).arg(label), m_list);
        item->setData(IndexRole, i);
        item->setData(LabelRole, label);
        item->setData(FutureRole, i > current);
        item->setData(kit::RowDelegate::NoteRole, note.join(QStringLiteral(" \u00b7 ")));
        item->setToolTip(item->text() + QLatin1Char('\n') + item->data(kit::RowDelegate::NoteRole).toString());
        if (i == current)
            m_list->setCurrentItem(item);
    }
    m_times = times;

    applyFilter();
    if (QListWidgetItem *cur = m_list->currentItem())
        m_list->scrollToItem(cur, QAbstractItemView::EnsureVisible);
    updateFooter();
}

void HistoryPanel::applyFilter()
{
    if (!m_list)
        return;
    const QString needle = m_bar->searchText();
    for (int i = 0; i < m_list->count(); ++i) {
        QListWidgetItem *item = m_list->item(i);
        item->setHidden(!needle.isEmpty()
            && !item->data(LabelRole).toString().contains(needle, Qt::CaseInsensitive));
    }
}

void HistoryPanel::updateFooter()
{
    QUndoStack *stack = m_ctx.doc ? m_ctx.doc->undoStack() : nullptr;
    m_undoBtn->setEnabled(stack && stack->canUndo());
    m_redoBtn->setEnabled(stack && stack->canRedo());
    m_clearBtn->setEnabled(stack && stack->count() > 0);
    if (!stack) {
        m_statusLabel->clear();
        return;
    }
    if (stack->count() == 0) {
        m_statusLabel->setText(tr("Draw something to start."));
        return;
    }
    qint64 total = 0;
    for (int i = 0; i < stack->count(); ++i)
        total += bytesOf(stack->command(i));
    m_statusLabel->setText(
        tr("Step %1 of %2 \u00b7 %3").arg(stack->index()).arg(stack->count()).arg(sizeText(total)));
}

WP_REGISTER_PANEL({ "history", QT_TRANSLATE_NOOP("wp::Panels", "History"),
    Qt::RightDockWidgetArea, false, 28, "right-top",
    [](const AppContext &ctx, QWidget *parent) -> QWidget * {
        return new HistoryPanel(ctx, parent);
    } })

} // namespace wp
