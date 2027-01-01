#include "panels/pages/PagesPanel.h"

#include "app/Theme.h"
#include "canvas/CanvasView.h"
#include "core/Document.h"
#include "core/Pages.h"
#include "core/Scene.h"
#include "io/export/PageExportCommand.h"
#include "io/export/SlideExportCommand.h"
#include "panels/pages/PageThumbnails.h"
#include "widgets/kit/InlineEdit.h"
#include "widgets/kit/Panel.h"

#include <QApplication>
#include <QDropEvent>
#include <QKeyEvent>
#include <QListView>
#include <QMenu>
#include <QPainter>
#include <QPlainTextEdit>
#include <QStyledItemDelegate>
#include <QUndoStack>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <functional>

namespace wp {

QString pagesTitle(const Document *doc)
{
    const ProjectKind kind = doc ? doc->scene().kind : ProjectKind::Animation;
    if (kind == ProjectKind::Webtoon)
        return QCoreApplication::translate("wp::PagesPanel", "Parts");
    if (kind == ProjectKind::Slides)
        return QCoreApplication::translate("wp::PagesPanel", "Slides");
    return QCoreApplication::translate("wp::PagesPanel", "Pages");
}

// ---- The list ------------------------------------------------------------------------

PageListModel::PageListModel(Document *doc, QObject *parent)
    : QAbstractListModel(parent)
    , m_doc(doc)
{
    m_names = doc->pages();
}

int PageListModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(m_names.size());
}

QVariant PageListModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= m_names.size())
        return {};
    if (role == Qt::DisplayRole || role == Qt::AccessibleTextRole)
        return m_names[index.row()];
    return {};
}

Qt::ItemFlags PageListModel::flags(const QModelIndex &index) const
{
    if (!index.isValid())
        return Qt::ItemIsDropEnabled; // Between the rows
    return Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsDragEnabled;
}

bool PageListModel::refresh()
{
    const QStringList now = m_doc->pages();
    if (now == m_names)
        return false;
    beginResetModel();
    m_names = now;
    endResetModel();
    return true;
}

namespace {

    QSize thumbBox() { return { kit::px(52), kit::px(66) }; }

    class PageDelegate : public QStyledItemDelegate {
    public:
        PageDelegate(PagesPanel *panel, Document *doc)
            : QStyledItemDelegate(panel)
            , m_panel(panel)
            , m_doc(doc)
        {
        }

        QSize sizeHint(const QStyleOptionViewItem &, const QModelIndex &) const override
        {
            return { kit::px(100), thumbBox().height() + kit::px(10) };
        }

        void paint(QPainter *p, const QStyleOptionViewItem &opt, const QModelIndex &idx) const override
        {
            const int row = idx.row();
            const QString name = idx.data().toString();
            const bool chosen = opt.state & QStyle::State_Selected;
            const bool edited = name == m_doc->scene().timelineName;
            const auto &c = Theme::colors();
            const QRectF r = QRectF(opt.rect).adjusted(2, 1, -2, -1);
            p->save();
            p->setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
            kit::drawRow(*p, r, chosen, opt.state & QStyle::State_MouseOver);
            const auto [first, last] = m_panel->inView();
            if (first >= 0 && row >= first && row <= last)
                p->fillRect(QRectF(r.left() + 1, r.top() + 1, kit::px(3), r.height() - 2), c.accent);

            const QSize box = thumbBox();
            const QRectF area(r.left() + kit::px(8), r.center().y() - box.height() / 2.0, box.width(), box.height());
            const qreal dpr = opt.widget ? opt.widget->devicePixelRatioF() : 1.0;
            const QImage image = m_panel->thumbnails()->picture(name, box * dpr);
            QRectF at = area;
            if (!image.isNull()) {
                const QSizeF size = QSizeF(image.size()).scaled(area.size(), Qt::KeepAspectRatio);
                at = QRectF(area.center() - QPointF(size.width() / 2, size.height() / 2), size);
                p->drawImage(at, image);
            } else {
                at = area.adjusted(kit::px(6), 0, -kit::px(6), 0);
                p->fillRect(at, kit::track());
            }
            p->setBrush(Qt::NoBrush);
            p->setPen(edited ? QPen(c.accent, kit::px(2)) : QPen(c.textDim, 0.6));
            p->drawRect(edited ? at.adjusted(-1, -1, 1, 1) : at);

            const double left = area.right() + kit::px(10);
            const double line = p->fontMetrics().height();
            const QRectF top(left, r.center().y() - line, r.right() - left - kit::px(6), line);
            QFont bold = p->font();
            bold.setBold(edited);
            p->setFont(bold);
            kit::drawLabel(*p, top, QStringLiteral("%1  %2").arg(row + 1).arg(name),
                edited && !chosen ? c.accent : kit::rowText(chosen));
            bold.setBold(false);
            p->setFont(bold);
            // What else there is to know: the size, or how the notes start.
            QString more;
            if (const Scene *s = pages::find(m_doc->scene(), name)) {
                if (m_doc->scene().kind == ProjectKind::Slides)
                    more = s->pageNotes.section(QLatin1Char('\n'), 0, 0);
                else
                    more = QStringLiteral("%1 × %2").arg(s->width).arg(s->height);
            }
            kit::drawLabel(*p, top.translated(0, line), more, chosen ? kit::rowText(true) : c.textDim);
            p->restore();
        }

    private:
        PagesPanel *m_panel;
        Document *m_doc;
    };

} // namespace

// ---- The panel -----------------------------------------------------------------------

PagesPanel::PagesPanel(const AppContext &ctx, QWidget *parent)
    : QWidget(parent)
    , m_ctx(ctx)
    , m_doc(ctx.doc)
{
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    m_bar = new kit::PanelBar(this);
    m_add = m_bar->add(QStringLiteral("actions/add"), tr("Add after the current one"),
        [this] { addAfter(m_doc->currentPage()); });
    m_duplicate = m_bar->add(QStringLiteral("actions/duplicate"), tr("Duplicate"), [this] { duplicate(chosen()); });
    m_delete = m_bar->add(QStringLiteral("actions/delete"), tr("Delete"), [this] { remove(chosen()); });
    kit::IconButton *more = m_bar->addRight(QStringLiteral("actions/more"), tr("More"));
    connect(more, &QToolButton::clicked, this, [this, more] { showMenu(more->mapToGlobal(QPoint(0, more->height()))); });
    root->addWidget(m_bar);

    m_model = new PageListModel(m_doc, this);
    m_thumbs = new PageThumbnails(m_doc, this);
    m_view = new QListView(this);
    m_view->setModel(m_model);
    m_view->setItemDelegate(new PageDelegate(this, m_doc));
    m_view->setUniformItemSizes(true);
    kit::makeFlat(m_view);
    m_view->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_view->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_view->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    m_view->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_view->setDragDropMode(QAbstractItemView::InternalMove);
    m_view->setDefaultDropAction(Qt::MoveAction);
    m_view->setDropIndicatorShown(true);
    m_view->setContextMenuPolicy(Qt::CustomContextMenu);
    m_view->setMouseTracking(true);
    m_view->installEventFilter(this);
    m_view->viewport()->installEventFilter(this);
    root->addWidget(m_view, 1);

    m_notesBox = new QWidget(this);
    auto *notes = new QVBoxLayout(m_notesBox);
    notes->setContentsMargins(kit::px(6), kit::px(4), kit::px(6), kit::px(6));
    m_notes = new QPlainTextEdit(m_notesBox);
    m_notes->setPlaceholderText(tr("Notes for this slide"));
    m_notes->setFixedHeight(kit::px(90));
    m_notes->setTabChangesFocus(true);
    notes->addWidget(m_notes);
    m_seconds = new kit::SliderBar(tr("Seconds in a video"), 0, 60, 0, 0, m_notesBox);
    m_seconds->setDefaultValue(0);
    m_seconds->setToolTip(tr("0: the time chosen at export"));
    notes->addWidget(m_seconds);
    connect(m_seconds, &kit::SliderBar::valueChanged, this,
        [this](double v) { m_doc->setPageSeconds(std::round(v)); });
    root->addWidget(m_notesBox);
    connect(m_notes, &QPlainTextEdit::textChanged, this, [this] {
        if (!m_readingNotes)
            m_doc->setPageNotes(m_notes->toPlainText());
    });

    connect(m_view->selectionModel(), &QItemSelectionModel::currentChanged, this,
        [this](const QModelIndex &now) {
            if (now.isValid() && !m_switching && QApplication::keyboardModifiers() == Qt::NoModifier)
                goTo(now.row());
        });
    connect(m_view, &QListView::clicked, this, [this](const QModelIndex &i) {
        // Again on the edited page: back to it on the strip.
        if (QApplication::keyboardModifiers() == Qt::NoModifier)
            goTo(i.row());
    });
    connect(m_view, &QListView::doubleClicked, this, [this](const QModelIndex &i) { rename(i.row()); });
    connect(m_view, &QWidget::customContextMenuRequested, this,
        [this](const QPoint &at) { showMenu(m_view->viewport()->mapToGlobal(at)); });

    // Drawing changes the edited page's picture; it is made again at rest.
    m_redraw.setSingleShot(true);
    m_redraw.setInterval(300);
    connect(&m_redraw, &QTimer::timeout, m_view->viewport(), qOverload<>(&QWidget::update));
    const auto edited = [this] {
        m_thumbs->touch(m_doc->scene().timelineName);
        if (isVisible() && !m_redraw.isActive())
            m_redraw.start();
    };
    connect(m_doc, &Document::sceneChanged, this, edited);
    connect(m_doc, &Document::paletteChanged, this, [this] {
        m_thumbs->touchAll();
        if (isVisible())
            m_redraw.start();
    });
    connect(m_thumbs, &PageThumbnails::ready, m_view->viewport(), qOverload<>(&QWidget::update));
    connect(m_doc, &Document::pagesChanged, this, &PagesPanel::refresh);
    connect(m_doc, &Document::projectKindChanged, this, &PagesPanel::refresh);
    connect(m_doc, &Document::sceneSettingsChanged, this, &PagesPanel::refresh);
    connect(m_doc, &Document::documentReset, this, &PagesPanel::refresh);
    connect(m_doc, &Document::projectReplaced, this, [this] {
        m_thumbs->clear();
        refresh();
    });
    if (m_ctx.canvas)
        connect(m_ctx.canvas, &CanvasView::viewChanged, this, &PagesPanel::follow);
    refresh();
}

void PagesPanel::refresh()
{
    const bool listChanged = m_model->refresh();
    const int here = m_doc->currentPage();
    if (listChanged || (!m_switching && m_view->currentIndex().row() != here))
        selectRow(here);
    const bool slides = m_doc->scene().kind == ProjectKind::Slides;
    m_notesBox->setVisible(slides);
    readNotes();
    m_seconds->setValue(m_doc->scene().pageSeconds);
    m_delete->setEnabled(m_model->rowCount() > 1);
    follow();
    m_view->viewport()->update();
}

void PagesPanel::selectRow(int row)
{
    const QModelIndex i = m_model->index(row);
    const bool was = std::exchange(m_switching, true);
    m_view->selectionModel()->setCurrentIndex(i, QItemSelectionModel::ClearAndSelect);
    m_view->scrollTo(i);
    m_switching = was;
}

void PagesPanel::readNotes()
{
    if (m_notes->toPlainText() == m_doc->scene().pageNotes)
        return;
    m_readingNotes = true;
    m_notes->setPlainText(m_doc->scene().pageNotes);
    m_readingNotes = false;
}

void PagesPanel::follow()
{
    if (!m_ctx.canvas || !isVisible())
        return;
    const auto now = m_ctx.canvas->pagesInView();
    if (now == m_inView)
        return;
    const auto before = std::exchange(m_inView, now);
    if (now.first >= 0) {
        // The end that moved on comes into the list.
        const bool down = now.first > before.first || now.second > before.second;
        m_view->scrollTo(m_model->index(down ? now.second : now.first));
    }
    m_view->viewport()->update();
}

void PagesPanel::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    m_inView = { -1, -1 };
    refresh();
}

QVector<int> PagesPanel::chosen() const
{
    QVector<int> rows;
    const QModelIndexList list = m_view->selectionModel()->selectedIndexes();
    for (const QModelIndex &i : list)
        rows << i.row();
    std::sort(rows.begin(), rows.end());
    if (rows.isEmpty())
        rows << m_doc->currentPage();
    return rows;
}

void PagesPanel::goTo(int row)
{
    const bool was = std::exchange(m_switching, true);
    if (m_ctx.canvas)
        m_ctx.canvas->showPage(row);
    else
        m_doc->goToPage(row);
    m_switching = was;
    m_view->viewport()->update();
}

void PagesPanel::addAfter(int row)
{
    if (m_doc->addPage(row))
        goTo(m_doc->currentPage());
    selectRow(m_doc->currentPage());
}

void PagesPanel::duplicate(const QVector<int> &rows)
{
    if (rows.isEmpty())
        return;
    m_doc->beginMacro(tr("Duplicate Pages"));
    for (auto it = rows.crbegin(); it != rows.crend(); ++it)
        m_doc->addPage(*it, true);
    m_doc->endMacro();
    selectRow(m_doc->currentPage());
}

void PagesPanel::remove(const QVector<int> &rows)
{
    if (rows.isEmpty() || m_doc->pages().size() < 2)
        return;
    m_doc->beginMacro(tr("Delete Pages"));
    for (auto it = rows.crbegin(); it != rows.crend(); ++it)
        m_doc->removePage(*it); // The last one stays
    m_doc->endMacro();
    selectRow(m_doc->currentPage());
}

void PagesPanel::moveRows(const QVector<int> &rows, int before)
{
    const QStringList now = m_doc->pages();
    QStringList moved, order;
    int at = std::clamp(before, 0, int(now.size()));
    for (int i = 0; i < now.size(); ++i) {
        if (rows.contains(i)) {
            moved << now[i];
            if (i < before)
                --at;
        } else {
            order << now[i];
        }
    }
    for (int i = 0; i < moved.size(); ++i)
        order.insert(at + i, moved[i]);
    if (order == now)
        return;
    m_doc->beginMacro(tr("Move Pages"));
    for (int i = 0; i < order.size(); ++i) {
        const int from = int(m_doc->pages().indexOf(order[i]));
        if (from != i)
            m_doc->movePage(from, i);
    }
    m_doc->endMacro();
    // What was moved stays chosen.
    const bool was = std::exchange(m_switching, true);
    selectRow(at);
    for (int i = 1; i < moved.size(); ++i)
        m_view->selectionModel()->select(m_model->index(at + i), QItemSelectionModel::Select);
    m_switching = was;
}

void PagesPanel::rename(int row)
{
    if (row < 0 || row >= m_model->rowCount())
        return;
    QRect r = m_view->visualRect(m_model->index(row));
    r.setLeft(r.left() + thumbBox().width() + kit::px(16));
    r = QRect(r.left(), r.center().y() - kit::rowHeight() / 2, r.width() - kit::px(6), kit::rowHeight());
    kit::InlineEdit::open(m_view->viewport(), r, m_model->names().at(row), [this, row](const QString &text) {
        m_doc->renamePage(row, text);
        selectRow(m_doc->currentPage());
    });
}

void PagesPanel::setHeights(const QVector<int> &rows, int height)
{
    const int here = m_doc->currentPage();
    m_doc->beginMacro(tr("Page Height"));
    for (int row : rows) {
        m_doc->goToPage(row);
        m_doc->setPageHeight(height);
    }
    m_doc->goToPage(here);
    m_doc->endMacro();
    m_thumbs->touchAll();
    m_view->viewport()->update();
}

void PagesPanel::showHeightCard(const QVector<int> &rows)
{
    if (rows.isEmpty())
        return;
    delete m_card;
    const Scene *s = pages::find(m_doc->scene(), m_model->names().value(rows.first()));
    if (!s)
        return;
    auto *content = new QWidget;
    auto *box = new QVBoxLayout(content);
    auto *slider = new kit::SliderBar(tr("Height"), 100, 8000, s->height, 0, content);
    slider->setSuffix(QStringLiteral(" px"));
    slider->setDefaultValue(1280);
    box->addWidget(slider);
    content->setMinimumWidth(kit::px(220));
    connect(slider, &kit::SliderBar::editingFinished, this,
        [this, rows, slider] { setHeights(rows, qRound(slider->value())); });
    m_card = new kit::Card(window());
    m_card->setContent(content);
    const QRect r = m_view->visualRect(m_model->index(rows.first()));
    m_card->openAt(QRect(m_view->viewport()->mapTo(window(), r.topLeft()), r.size()), Qt::LeftEdge);
}

void PagesPanel::showMenu(const QPoint &at)
{
    const QVector<int> rows = chosen();
    const int count = m_model->rowCount();
    const ProjectKind kind = m_doc->scene().kind;
    auto *menu = new QMenu(this);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    menu->addAction(tr("Insert Before"), this, [this, rows] { addAfter(rows.first() - 1); });
    menu->addAction(tr("Insert After"), this, [this, rows] { addAfter(rows.last()); });
    menu->addAction(tr("Duplicate"), this, [this, rows] { duplicate(rows); });
    menu->addSeparator();
    menu->addAction(tr("Rename"), this, [this, rows] { rename(rows.first()); })->setEnabled(rows.size() == 1);
    if (kind == ProjectKind::Webtoon)
        menu->addAction(tr("Height..."), this, [this, rows] { showHeightCard(rows); });
    menu->addAction(tr("Move Up"), this, [this, rows] { moveRows(rows, rows.first() - 1); })
        ->setEnabled(rows.first() > 0);
    menu->addAction(tr("Move Down"), this, [this, rows] { moveRows(rows, rows.last() + 2); })
        ->setEnabled(rows.last() < count - 1);
    menu->addSeparator();
    if (kind == ProjectKind::Webtoon)
        menu->addAction(tr("Export Strip..."), this, [this, rows] {
            exportStripOf(m_ctx, rows.size() > 1 ? rows : QVector<int>());
        });
    else if (kind != ProjectKind::Animation)
        menu->addAction(tr("Export Slides..."), this, [this, rows] {
            exportSlidesOf(m_ctx, rows.size() > 1 ? rows : QVector<int>());
        });
    menu->addAction(tr("Delete"), this, [this, rows] { remove(rows); })->setEnabled(count > 1);
    menu->popup(at);
}

bool PagesPanel::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_view && event->type() == QEvent::ShortcutOverride) {
        // Delete removes pages here, not what is selected on the canvas.
        const int key = static_cast<QKeyEvent *>(event)->key();
        if (key == Qt::Key_Delete || key == Qt::Key_Backspace || key == Qt::Key_Home || key == Qt::Key_End
            || key == Qt::Key_Up || key == Qt::Key_Down || key == Qt::Key_F2) {
            event->accept();
            return true;
        }
    }
    if (watched == m_view && event->type() == QEvent::KeyPress) {
        const int key = static_cast<QKeyEvent *>(event)->key();
        if (key == Qt::Key_Delete || key == Qt::Key_Backspace) {
            remove(chosen());
            return true;
        }
        if (key == Qt::Key_F2) {
            rename(m_view->currentIndex().row());
            return true;
        }
    }
    if (watched == m_view->viewport() && event->type() == QEvent::Drop) {
        auto *drop = static_cast<QDropEvent *>(event);
        if (drop->source() != m_view)
            return false;
        const QModelIndex over = m_view->indexAt(drop->position().toPoint());
        int before = m_model->rowCount();
        if (over.isValid())
            before = over.row() + (drop->position().y() > m_view->visualRect(over).center().y() ? 1 : 0);
        drop->setDropAction(Qt::IgnoreAction); // The list reads the new order itself
        drop->accept();
        moveRows(chosen(), before);
        return true;
    }
    return QWidget::eventFilter(watched, event);
}

WP_REGISTER_PANEL({ "pages", QT_TRANSLATE_NOOP("wp::Panels", "Pages"), Qt::LeftDockWidgetArea, false, 29,
    "left-pages",
    [](const AppContext &ctx, QWidget *parent) -> QWidget * { return new PagesPanel(ctx, parent); },
    [](const AppContext &ctx) { return pagesTitle(ctx.doc); } })

} // namespace wp
