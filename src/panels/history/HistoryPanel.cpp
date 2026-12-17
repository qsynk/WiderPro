#include "panels/history/HistoryPanel.h"

#include "app/Theme.h"
#include "canvas/CanvasView.h"
#include "core/Document.h"
#include "tools/Tool.h"
#include "tools/ToolManager.h"
#include "widgets/KeyUtil.h"

#include <QEvent>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QToolButton>
#include <QUndoStack>
#include <QVBoxLayout>

#include <algorithm>

namespace wp {

HistoryPanel::HistoryPanel(const AppContext &ctx, QWidget *parent)
    : QWidget(parent)
    , m_ctx(ctx)
{
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(8, 8, 8, 8);
    root->setSpacing(6);

    m_filter = new QLineEdit(this);
    m_filter->setPlaceholderText(tr("Filter history..."));
    m_filter->setClearButtonEnabled(true);
    m_filter->installEventFilter(this);
    root->addWidget(m_filter);

    m_list = new QListWidget(this);
    m_list->setSelectionMode(QAbstractItemView::SingleSelection);
    m_list->setUniformItemSizes(true);
    m_list->setAlternatingRowColors(false);
    m_list->installEventFilter(this);
    root->addWidget(m_list, 1);

    auto *footer = new QHBoxLayout;
    footer->setSpacing(4);
    m_undoBtn = new QToolButton(this);
    m_undoBtn->setAutoRaise(true);
    m_undoBtn->setToolTip(tr("Undo one step"));
    m_redoBtn = new QToolButton(this);
    m_redoBtn->setAutoRaise(true);
    m_redoBtn->setToolTip(tr("Redo one step"));
    m_statusLabel = new QLabel(this);
    footer->addWidget(m_undoBtn);
    footer->addWidget(m_redoBtn);
    footer->addStretch(1);
    footer->addWidget(m_statusLabel);
    root->addLayout(footer);

    connect(m_filter, &QLineEdit::textChanged, this, [this](const QString &) { applyFilter(); });

    connect(m_list, &QListWidget::itemClicked, this, [this](QListWidgetItem *item) {
        if (!item || m_updating)
            return;
        jumpToIndex(item->data(Qt::UserRole).toInt());
    });
    connect(m_list, &QListWidget::itemActivated, this, [this](QListWidgetItem *item) {
        if (!item || m_updating)
            return;
        jumpToIndex(item->data(Qt::UserRole).toInt());
    });

    connect(m_undoBtn, &QToolButton::clicked, this, [this]() {
        if (m_ctx.doc)
            jumpToIndex(m_ctx.doc->undoStack()->index() - 1);
    });
    connect(m_redoBtn, &QToolButton::clicked, this, [this]() {
        if (m_ctx.doc)
            jumpToIndex(m_ctx.doc->undoStack()->index() + 1);
    });

    if (m_ctx.doc) {
        QUndoStack *stack = m_ctx.doc->undoStack();
        connect(stack, &QUndoStack::indexChanged, this, [this](int) { rebuild(); });
        connect(stack, &QUndoStack::cleanChanged, this, [this](bool) { rebuild(); });
        connect(stack, &QUndoStack::canUndoChanged, this, [this](bool) { updateFooter(); });
        connect(stack, &QUndoStack::canRedoChanged, this, [this](bool) { updateFooter(); });
        connect(m_ctx.doc, &Document::documentReset, this, [this]() { rebuild(); });
    }

    connect(ThemeNotifier::instance(), &ThemeNotifier::themeChanged, this, [this]() {
        refreshIcons();
        rebuild();
    });

    refreshIcons();
    rebuild();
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
    m_filter->setText(text);
}

bool HistoryPanel::eventFilter(QObject *watched, QEvent *event)
{
    if (event->type() == QEvent::ShortcutOverride) {
        auto *ke = static_cast<QKeyEvent *>(event);
        if (watched == m_filter && isPlainKey(ke)) {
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

void HistoryPanel::refreshIcons()
{
    const QIcon undoIcon = wp::icon(QStringLiteral("actions/undo"));
    const QIcon redoIcon = wp::icon(QStringLiteral("actions/redo"));
    if (!undoIcon.isNull())
        m_undoBtn->setIcon(undoIcon);
    else
        m_undoBtn->setText(tr("Undo"));
    if (!redoIcon.isNull())
        m_redoBtn->setIcon(redoIcon);
    else
        m_redoBtn->setText(tr("Redo"));
}

void HistoryPanel::rebuild()
{
    m_updating = true;
    m_list->clear();

    const ThemeColors &tc = Theme::colors();
    if (!m_ctx.doc) {
        m_updating = false;
        updateFooter();
        return;
    }

    QUndoStack *stack = m_ctx.doc->undoStack();
    const int count = stack->count();
    const int current = stack->index();
    const int clean = stack->cleanIndex();

    for (int i = 0; i <= count; ++i) {
        QString label = (i == 0) ? tr("Initial State") : stack->text(i - 1);
        if (label.isEmpty())
            label = tr("Edit %1").arg(i);
        const QString prefix = (i == current) ? QStringLiteral("\u25b6 ") : QStringLiteral("   ");
        QString display = prefix + (i == 0 ? label : QStringLiteral("%1. %2").arg(i).arg(label));
        if (i == clean)
            display += tr("  [Saved]");

        auto *item = new QListWidgetItem(display, m_list);
        item->setData(Qt::UserRole, i);
        item->setData(Qt::UserRole + 1, label);

        QFont f = item->font();
        f.setBold(i == current);
        item->setFont(f);

        if (i == current) {
            item->setForeground(tc.accent);
        } else if (i > current) {
            item->setForeground(tc.textDim);
        } else {
            item->setForeground(tc.text);
        }

        if (i == current)
            m_list->setCurrentItem(item);
    }

    applyFilter();
    if (QListWidgetItem *cur = m_list->currentItem())
        m_list->scrollToItem(cur, QAbstractItemView::EnsureVisible);

    m_updating = false;
    updateFooter();
}

void HistoryPanel::applyFilter()
{
    const QString needle = m_filter->text().trimmed();
    for (int i = 0; i < m_list->count(); ++i) {
        QListWidgetItem *item = m_list->item(i);
        const QString rawLabel = item->data(Qt::UserRole + 1).toString();
        const bool match = needle.isEmpty() || rawLabel.contains(needle, Qt::CaseInsensitive);
        item->setHidden(!match);
    }
}

void HistoryPanel::updateFooter()
{
    if (!m_ctx.doc) {
        m_undoBtn->setEnabled(false);
        m_redoBtn->setEnabled(false);
        m_statusLabel->clear();
        return;
    }
    QUndoStack *stack = m_ctx.doc->undoStack();
    m_undoBtn->setEnabled(stack->canUndo());
    m_redoBtn->setEnabled(stack->canRedo());
    m_statusLabel->setText(tr("Step %1 / %2").arg(stack->index()).arg(stack->count()));
}

WP_REGISTER_PANEL({ "history", QT_TRANSLATE_NOOP("wp::Panels", "History"),
    Qt::RightDockWidgetArea, false, 28, "right-top",
    [](const AppContext &ctx, QWidget *parent) -> QWidget * {
        return new HistoryPanel(ctx, parent);
    } })

} // namespace wp
