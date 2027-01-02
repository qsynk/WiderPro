#include "panels/history/DrawingVersionsPanel.h"

#include "app/CommandRegistry.h"
#include "app/MainWindow.h"
#include "app/Preferences.h"
#include "app/Theme.h"
#include "core/Document.h"
#include "render/Renderer.h"
#include "widgets/kit/Panel.h"

#include <QDateTime>
#include <QEvent>
#include <QListWidget>
#include <QLocale>
#include <QMenu>
#include <QPainter>
#include <QVBoxLayout>

namespace wp {

namespace {

    enum { IdRole = Qt::UserRole, SizeRole };

    QSize small() { return { kit::px(72), kit::px(44) }; }

    // Today only the time says enough.
    QString whenText(qint64 when)
    {
        const QDateTime at = QDateTime::fromMSecsSinceEpoch(when);
        const QLocale locale;
        if (at.date() == QDate::currentDate())
            return locale.toString(at.time(), QLocale::ShortFormat);
        return locale.toString(at, QLocale::ShortFormat);
    }

    class VersionDelegate : public QStyledItemDelegate {
    public:
        using QStyledItemDelegate::QStyledItemDelegate;
        QSize sizeHint(const QStyleOptionViewItem &, const QModelIndex &) const override
        {
            return { kit::px(120), small().height() + kit::px(8) };
        }
        void paint(QPainter *p, const QStyleOptionViewItem &option, const QModelIndex &index) const override
        {
            const bool on = option.state & QStyle::State_Selected;
            const QRectF r = QRectF(option.rect).adjusted(2, 1, -2, -1);
            p->save();
            p->setRenderHint(QPainter::Antialiasing);
            kit::drawRow(*p, r, on, option.state & QStyle::State_MouseOver);
            const QRectF at(r.left() + kit::px(4), r.center().y() - small().height() / 2.0,
                small().width(), small().height());
            const QImage img = index.data(Qt::DecorationRole).value<QImage>();
            if (!img.isNull())
                p->drawImage(at, img);
            const double line = p->fontMetrics().height();
            const double x = at.right() + kit::px(8), w = r.right() - x - kit::px(4);
            kit::drawLabel(*p, QRectF(x, r.center().y() - line, w, line),
                index.data(Qt::DisplayRole).toString(), kit::rowText(on));
            QColor dim = kit::rowText(on);
            dim.setAlphaF(0.65f);
            kit::drawLabel(*p, QRectF(x, r.center().y(), w, line), index.data(SizeRole).toString(), dim);
            p->restore();
        }
    };

} // namespace

DrawingVersionsPanel::DrawingVersionsPanel(const AppContext &ctx, QWidget *parent)
    : QWidget(parent)
    , m_ctx(ctx)
{
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    auto *bar = new kit::PanelBar(this);
    m_keep = bar->add(QStringLiteral("actions/add"), tr("Keep this version\nKeeps the drawing as it is now."),
        [this] { keepNow(); });
    m_back = bar->add(QStringLiteral("actions/undo"),
        tr("Put back\nThe drawing becomes the chosen version. Undo takes it back."), [this] { putBack(); });
    m_remove = bar->addRight(QStringLiteral("actions/delete"), tr("Forget the chosen version"), [this] {
        Scene &scene = m_ctx.doc->scene();
        if (const DrawingStatePtr state = history::find(scene, chosen()))
            scene.history.states.removeOne(state);
        refresh();
    });
    root->addWidget(bar);

    m_look = new QWidget(this);
    m_look->setMinimumHeight(kit::px(120));
    m_look->setToolTip(tr("Hold to compare with the drawing as it is now"));
    m_look->installEventFilter(this);
    root->addWidget(m_look, 2);

    m_list = new QListWidget(this);
    m_list->setItemDelegate(new VersionDelegate(m_list));
    m_list->setUniformItemSizes(true);
    kit::makeFlat(m_list);
    m_list->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    m_list->setContextMenuPolicy(Qt::CustomContextMenu);
    m_list->viewport()->installEventFilter(this);
    root->addWidget(m_list, 3);

    Preferences *prefs = Preferences::instance();
    m_limit = new kit::SliderBar(tr("Keep up to"), 0, 500,
        prefs->value("history/drawingMb", DrawingHistory::kDefaultMegabytes).toInt(), 0, this);
    m_limit->setSuffix(QStringLiteral(" MB"));
    m_limit->setCurve(2);
    m_limit->setDefaultValue(DrawingHistory::kDefaultMegabytes);
    m_limit->setToolTip(tr("Space for earlier versions in each project. The oldest go first; 0 keeps none."));
    connect(m_limit, &kit::SliderBar::editingFinished, this, [this] {
        const int mb = int(m_limit->value());
        Preferences::instance()->setValue(QStringLiteral("history/drawingMb"), mb);
        DrawingHistory::setLimit(qint64(mb) * 1024 * 1024);
        history::trim(m_ctx.doc->scene());
        refresh();
    });
    root->addWidget(m_limit);

    connect(m_list, &QListWidget::currentRowChanged, this, [this] {
        m_shown = {};
        update_();
    });
    connect(m_list, &QListWidget::itemDoubleClicked, this, [this] { putBack(); });
    connect(m_list, &QWidget::customContextMenuRequested, this, [this](const QPoint &at) {
        if (!m_list->itemAt(at))
            return;
        m_list->setCurrentItem(m_list->itemAt(at));
        QMenu menu;
        menu.addAction(tr("Put Back"), this, [this] { putBack(); });
        menu.addAction(tr("Forget This Version"), this, [this] { m_remove->click(); });
        menu.exec(m_list->viewport()->mapToGlobal(at));
    });

    m_refresh.setSingleShot(true);
    m_refresh.setInterval(60);
    connect(&m_refresh, &QTimer::timeout, this, &DrawingVersionsPanel::refresh);
    m_draw.setInterval(0);
    connect(&m_draw, &QTimer::timeout, this, &DrawingVersionsPanel::drawOne);
    Document *doc = m_ctx.doc;
    connect(doc, &Document::documentReset, this, &DrawingVersionsPanel::later);
    connect(doc, &Document::drawingChanged, this, &DrawingVersionsPanel::later);
    connect(doc, &Document::currentFrameChanged, this, &DrawingVersionsPanel::later);
    connect(doc, &Document::currentLayerChanged, this, &DrawingVersionsPanel::later);
    connect(doc, &Document::exposureChanged, this, &DrawingVersionsPanel::later);
    refresh();
}

void DrawingVersionsPanel::later()
{
    if (isVisible() && !m_refresh.isActive())
        m_refresh.start();
}

void DrawingVersionsPanel::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    refresh();
}

quint64 DrawingVersionsPanel::chosen() const
{
    const QListWidgetItem *item = m_list->currentItem();
    return item ? item->data(IdRole).toULongLong() : 0;
}

void DrawingVersionsPanel::refresh()
{
    const Layer *layer = m_ctx.doc->currentLayer();
    const Drawing *drawing = m_ctx.doc->currentDrawing();
    QVector<DrawingStatePtr> states;
    if (layer && drawing)
        states = m_ctx.doc->scene().history.of(layer->uid, drawing->name);
    bool same = states.size() == m_list->count();
    for (int i = 0; same && i < states.size(); ++i)
        same = m_list->item(i)->data(IdRole).toULongLong() == states[i]->id;
    if (!same) {
        const quint64 was = chosen();
        const QSignalBlocker block(m_list);
        m_list->clear();
        for (const DrawingStatePtr &state : std::as_const(states)) {
            auto *item = new QListWidgetItem(whenText(state->when), m_list);
            item->setData(IdRole, state->id);
            if (state->id == was)
                m_list->setCurrentItem(item);
        }
        if (!m_list->currentItem() && m_list->count())
            m_list->setCurrentRow(0);
        m_shown = {};
        m_draw.start();
    }
    update_();
}

QImage DrawingVersionsPanel::picture(quint64 id, const QSize &size) const
{
    const Scene &scene = m_ctx.doc->scene();
    const DrawingStatePtr state = history::find(scene, id);
    const Layer *layer = state ? m_ctx.doc->layer(state->layer) : nullptr;
    const auto drawing = layer ? state->drawing() : std::nullopt;
    if (!drawing)
        return {};
    const double dpr = devicePixelRatioF();
    QImage img = Renderer::renderThumbnail(*layer, *drawing, scene.palettes, size * dpr, Qt::white);
    img.setDevicePixelRatio(dpr);
    return img;
}

void DrawingVersionsPanel::drawOne()
{
    for (int i = 0; isVisible() && i < m_list->count(); ++i) {
        QListWidgetItem *item = m_list->item(i);
        if (item->data(Qt::DecorationRole).isValid())
            continue;
        const quint64 id = item->data(IdRole).toULongLong();
        item->setData(Qt::DecorationRole, picture(id, small()));
        if (const DrawingStatePtr state = history::find(m_ctx.doc->scene(), id))
            item->setData(SizeRole, QLocale().formattedDataSize(state->packed().size()));
        return;
    }
    m_draw.stop();
}

void DrawingVersionsPanel::update_()
{
    m_keep->setEnabled(m_ctx.doc->currentDrawing() != nullptr);
    m_back->setEnabled(chosen() != 0);
    m_remove->setEnabled(chosen() != 0);
    m_look->update();
}

void DrawingVersionsPanel::keepNow()
{
    history::keepCurrent(*m_ctx.doc);
    refresh();
}

void DrawingVersionsPanel::putBack()
{
    if (!chosen())
        return;
    history::putBack(*m_ctx.doc, chosen());
    refresh();
}

bool DrawingVersionsPanel::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_list->viewport() && event->type() == QEvent::Show)
        m_draw.start();
    if (watched != m_look)
        return false;
    if (event->type() == QEvent::MouseButtonPress || event->type() == QEvent::MouseButtonRelease) {
        m_now = event->type() == QEvent::MouseButtonPress;
        m_shown = {};
        m_look->update();
        return true;
    }
    if (event->type() == QEvent::Resize) {
        m_shown = {};
        return false;
    }
    if (event->type() != QEvent::Paint)
        return false;
    QPainter p(m_look);
    const QRect area = m_look->rect().adjusted(kit::px(6), kit::px(6), -kit::px(6), -kit::px(6));
    if (!m_list->count()) {
        p.setPen(Theme::colors().textDim);
        p.drawText(area, Qt::AlignCenter | Qt::TextWordWrap,
            m_ctx.doc->currentDrawing()
                ? tr("Earlier versions of this drawing appear here as you work. Press + to keep one now.")
                : tr("Choose a frame with a drawing."));
        return true;
    }
    if (m_shown.isNull()) {
        const Layer *layer = m_ctx.doc->currentLayer();
        const Drawing *drawing = m_ctx.doc->currentDrawing();
        if (m_now && layer && drawing) {
            const double dpr = devicePixelRatioF();
            m_shown = Renderer::renderThumbnail(
                *layer, *drawing, m_ctx.doc->scene().palettes, area.size() * dpr, Qt::white);
            m_shown.setDevicePixelRatio(dpr);
        } else {
            m_shown = picture(chosen(), area.size());
        }
    }
    p.drawImage(area.topLeft(), m_shown);
    if (m_now) {
        p.setPen(QColor(60, 60, 60));
        p.drawText(area.adjusted(kit::px(6), kit::px(4), 0, 0), Qt::AlignTop | Qt::AlignLeft, tr("Now"));
    }
    return true;
}

WP_REGISTER_PANEL({ "versions", QT_TRANSLATE_NOOP("wp::Panels", "Drawing Versions"),
    Qt::RightDockWidgetArea, false, 29, "right-top",
    [](const AppContext &ctx, QWidget *parent) -> QWidget * {
        return new DrawingVersionsPanel(ctx, parent);
    } })

WP_REGISTER_COMMAND({ "drawing.versions", QT_TRANSLATE_NOOP("wp::Commands", "Earlier Versions of Drawing"),
    "Drawing", 150, {},
    [](const AppContext &ctx) {
        if (auto *window = qobject_cast<MainWindow *>(ctx.window))
            window->showPanel(QStringLiteral("versions"));
    },
    {}, {}, "cspui/panel-versions" })

} // namespace wp
