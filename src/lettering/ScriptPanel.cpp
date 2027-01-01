#include "lettering/ScriptPanel.h"

#include "app/MainWindow.h"
#include "app/Theme.h"
#include "core/Document.h"
#include "core/Pages.h"
#include "core/Scene.h"
#include "lettering/Balloon.h"
#include "widgets/kit/Panel.h"

#include <QAbstractTextDocumentLayout>
#include <QFile>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QPainter>
#include <QPlainTextEdit>
#include <QSaveFile>
#include <QScrollBar>
#include <QStyledItemDelegate>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>

namespace wp {

namespace {

    constexpr int kNote = Qt::UserRole + 1;

    class LineDelegate : public QStyledItemDelegate {
    public:
        using QStyledItemDelegate::QStyledItemDelegate;

        QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const override
        {
            const QFontMetrics fm(option.font);
            const auto *view = qobject_cast<const QAbstractItemView *>(option.widget);
            const int width = std::max(100, view ? view->viewport()->width() : option.rect.width()) - kit::px(16);
            const QRect words = fm.boundingRect(QRect(0, 0, width, 10000), Qt::TextWordWrap,
                index.data(Qt::DisplayRole).toString());
            const int lines = std::clamp(words.height() / std::max(1, fm.lineSpacing()), 1, 4);
            return { width, (lines + 1) * fm.lineSpacing() + kit::px(10) };
        }

        void paint(QPainter *p, const QStyleOptionViewItem &option, const QModelIndex &index) const override
        {
            const bool chosen = option.state & QStyle::State_Selected;
            const QRectF row = QRectF(option.rect).adjusted(2, 1, -2, -1);
            p->save();
            kit::drawRow(*p, row, chosen, option.state & QStyle::State_MouseOver);
            const QRectF inner = row.adjusted(kit::px(6), kit::px(4), -kit::px(6), -kit::px(4));
            const QFontMetrics fm(option.font);
            QColor note = kit::rowText(chosen);
            note.setAlphaF(0.65);
            p->setFont(option.font);
            kit::drawLabel(*p, QRectF(inner.left(), inner.top(), inner.width(), fm.lineSpacing()),
                index.data(kNote).toString(), note);
            p->setPen(kit::rowText(chosen));
            p->setClipRect(inner);
            p->drawText(inner.adjusted(0, fm.lineSpacing(), 0, 0), Qt::TextWordWrap,
                index.data(Qt::DisplayRole).toString());
            p->restore();
        }

        QWidget *createEditor(QWidget *parent, const QStyleOptionViewItem &, const QModelIndex &) const override
        {
            auto *editor = new QPlainTextEdit(parent);
            editor->setTabChangesFocus(true);
            return editor;
        }
        void setEditorData(QWidget *editor, const QModelIndex &index) const override
        {
            static_cast<QPlainTextEdit *>(editor)->setPlainText(index.data(Qt::EditRole).toString());
        }
        void setModelData(QWidget *editor, QAbstractItemModel *model, const QModelIndex &index) const override
        {
            model->setData(index, static_cast<QPlainTextEdit *>(editor)->toPlainText(), Qt::EditRole);
        }
        void updateEditorGeometry(
            QWidget *editor, const QStyleOptionViewItem &option, const QModelIndex &) const override
        {
            editor->setGeometry(option.rect.adjusted(2, 1, -2, -1));
        }

    protected:
        bool eventFilter(QObject *watched, QEvent *event) override
        {
            // Enter makes a new line; with Ctrl it is done.
            if (event->type() == QEvent::KeyPress) {
                const auto *key = static_cast<QKeyEvent *>(event);
                if ((key->modifiers() & Qt::ControlModifier)
                    && (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter)) {
                    auto *editor = qobject_cast<QWidget *>(watched);
                    emit commitData(editor);
                    emit closeEditor(editor);
                    return true;
                }
            }
            return QStyledItemDelegate::eventFilter(watched, event);
        }
    };

} // namespace

ScriptPanel::ScriptPanel(const AppContext &ctx, QWidget *parent)
    : QWidget(parent)
    , m_ctx(ctx)
{
    auto *v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(2);
    auto *bar = new kit::PanelBar(this);
    bar->addToggle(QStringLiteral("cspui/panel-pages"), tr("All pages"), m_all, [this](bool on) { setAllPages(on); });
    bar->add(QStringLiteral("actions/import"), tr("Import words from a CSV or JSON file"), [this]() {
        const QString path = QFileDialog::getOpenFileName(
            this, tr("Import Words"), {}, tr("Tables and JSON (*.csv *.json *.tsv *.txt)"));
        if (!path.isEmpty())
            importFrom(path);
    });
    bar->add(QStringLiteral("actions/export"), tr("Export these words as a CSV or JSON file"), [this]() {
        const QString path = QFileDialog::getSaveFileName(
            this, tr("Export Words"), QStringLiteral("script.csv"), tr("Table (*.csv);;JSON (*.json)"));
        if (!path.isEmpty())
            exportTo(path);
    });
    bar->addSearch(tr("Find in the words"), [this](const QString &text) { setSearch(text); });
    v->addWidget(bar);

    m_replaceRow = new QWidget(this);
    auto *row = new QHBoxLayout(m_replaceRow);
    row->setContentsMargins(kit::px(4), 0, kit::px(4), 0);
    m_replace = new QLineEdit(m_replaceRow);
    m_replace->setPlaceholderText(tr("Replace with"));
    row->addWidget(m_replace, 1);
    auto *all = new QToolButton(m_replaceRow);
    all->setText(tr("Replace all"));
    connect(all, &QToolButton::clicked, this, [this]() { replaceAll(m_replace->text()); });
    row->addWidget(all);
    m_replaceRow->hide();
    v->addWidget(m_replaceRow);

    m_list = new QListWidget(this);
    kit::makeFlat(m_list);
    m_list->setItemDelegate(new LineDelegate(m_list));
    m_list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_list->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    m_list->setResizeMode(QListView::Adjust);
    m_list->setMouseTracking(true);
    m_list->setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed);
    m_list->setContextMenuPolicy(Qt::CustomContextMenu);
    v->addWidget(m_list, 1);
    m_empty = new QLabel(tr("No words here yet. The Balloon and Text tools add them."), this);
    m_empty->setWordWrap(true);
    m_empty->setAlignment(Qt::AlignCenter);
    v->addWidget(m_empty, 1);

    connect(m_list, &QListWidget::itemChanged, this, [this](QListWidgetItem *item) {
        if (!m_filling)
            setText(m_list->row(item), item->text());
    });
    connect(m_list, &QListWidget::itemClicked, this,
        [this](QListWidgetItem *item) { goTo(m_list->row(item), false); });
    connect(m_list, &QWidget::customContextMenuRequested, this, [this](const QPoint &at) {
        QListWidgetItem *item = m_list->itemAt(at);
        if (!item)
            return;
        QMenu menu(this);
        menu.addAction(tr("Change the words"), this, [this, item]() { m_list->editItem(item); });
        menu.addAction(tr("Show on the canvas"), this, [this, row = m_list->row(item)]() { goTo(row, true); });
        menu.exec(m_list->viewport()->mapToGlobal(at));
    });

    m_later.setSingleShot(true);
    m_later.setInterval(150);
    connect(&m_later, &QTimer::timeout, this, &ScriptPanel::refresh);
    Document *doc = m_ctx.doc;
    connect(doc, &Document::drawingChanged, this, &ScriptPanel::later);
    connect(doc, &Document::layersChanged, this, &ScriptPanel::later);
    connect(doc, &Document::exposureChanged, this, &ScriptPanel::later);
    connect(doc, &Document::pagesChanged, this, &ScriptPanel::later);
    connect(doc, &Document::documentReset, this, &ScriptPanel::later);
}

void ScriptPanel::later()
{
    m_stale = true;
    // A hidden panel does nothing.
    if (isVisible() && !m_later.isActive())
        m_later.start();
}

void ScriptPanel::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    if (m_stale)
        refresh();
}

void ScriptPanel::refresh()
{
    // Not under the words that are being typed.
    if (QWidget *editing = m_list->viewport()->findChild<QPlainTextEdit *>(); editing && editing->isVisible()) {
        m_later.start();
        return;
    }
    m_stale = false;
    const auto all = lettering::lines(*m_ctx.doc, m_all);
    m_lines.clear();
    for (const auto &line : all)
        if (m_search.isEmpty() || line.text.contains(m_search, Qt::CaseInsensitive))
            m_lines << line;
    const int scrolled = m_list->verticalScrollBar()->value();
    const int row = m_list->currentRow();
    m_filling = true;
    m_list->clear();
    for (const auto &line : std::as_const(m_lines)) {
        auto *item = new QListWidgetItem(line.text, m_list);
        bool known = false;
        const auto shape = lettering::shapeFromId(line.kind, &known);
        const QString kind = known ? lettering::shapeName(shape) : tr("Text");
        item->setData(kNote, m_all ? line.pageName + QStringLiteral(" · ") + kind : kind);
        item->setFlags(item->flags() | Qt::ItemIsEditable);
    }
    m_list->setCurrentRow(std::min(row, int(m_list->count()) - 1));
    m_list->doItemsLayout();
    m_list->verticalScrollBar()->setValue(scrolled);
    m_filling = false;
    m_list->setVisible(!m_lines.isEmpty());
    m_empty->setVisible(m_lines.isEmpty());
}

void ScriptPanel::setAllPages(bool on)
{
    m_all = on;
    refresh();
}

void ScriptPanel::setSearch(const QString &text)
{
    m_search = text;
    m_replaceRow->setVisible(!text.isEmpty());
    refresh();
}

void ScriptPanel::say(const QString &message)
{
    if (auto *window = qobject_cast<MainWindow *>(m_ctx.window))
        window->showStatus(message);
}

void ScriptPanel::report(const lettering::Applied &applied)
{
    QString message = tr("%n text(s) changed", nullptr, applied.changed);
    if (applied.unknown)
        message += QStringLiteral(", ") + tr("%n not found", nullptr, applied.unknown);
    if (!applied.missing.isEmpty())
        message += QStringLiteral(", ") + tr("the font has no letters for %1").arg(applied.missing.left(20));
    say(message);
    refresh();
}

void ScriptPanel::setText(int row, const QString &text)
{
    if (row < 0 || row >= m_lines.size() || m_lines[row].text == text)
        return;
    const lettering::Line line = m_lines[row];
    const auto applied = lettering::apply(
        *m_ctx.doc, { { line.pageName, line.key(), text } }, tr("Change Words"));
    if (!applied.missing.isEmpty() || applied.unknown)
        report(applied);
    else
        later();
    m_lines[row].text = text;
}

void ScriptPanel::replaceAll(const QString &with)
{
    if (!m_search.isEmpty())
        report(lettering::replaceAll(*m_ctx.doc, m_search, with, m_all));
}

void ScriptPanel::goTo(int row, bool leaf)
{
    if (row < 0 || row >= m_lines.size())
        return;
    const lettering::Line line = m_lines[row];
    Document *doc = m_ctx.doc;
    if (line.page != doc->currentPage()) {
        // Leafing is a step of its own, so only when asked for.
        if (!leaf)
            return;
        doc->goToPage(line.page);
    }
    doc->setCurrentLayer(line.layer);
    doc->setCurrentFrame(line.frame);
}

bool ScriptPanel::exportTo(const QString &path)
{
    const auto all = lettering::lines(*m_ctx.doc, m_all);
    const bool json = path.endsWith(QLatin1String(".json"), Qt::CaseInsensitive);
    QSaveFile file(path);
    const QByteArray data = json ? lettering::toJson(all) : lettering::toCsv(all);
    if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size() || !file.commit()) {
        say(tr("The file could not be written."));
        return false;
    }
    say(tr("%n text(s) exported", nullptr, int(all.size())));
    return true;
}

bool ScriptPanel::importFrom(const QString &path)
{
    QFile file(path);
    QString why = tr("The file could not be read.");
    if (file.open(QIODevice::ReadOnly) && file.size() < 20 * 1024 * 1024) {
        why.clear();
        const auto changes = lettering::readChanges(file.readAll(), &why);
        if (why.isEmpty()) {
            report(lettering::apply(*m_ctx.doc, changes, tr("Import Words")));
            return true;
        }
    }
    say(why);
    return false;
}

WP_REGISTER_PANEL({ "script", QT_TRANSLATE_NOOP("wp::Panels", "Script"), Qt::RightDockWidgetArea, false, 70, "layers",
    [](const AppContext &ctx, QWidget *parent) -> QWidget * { return new ScriptPanel(ctx, parent); } })

} // namespace wp
