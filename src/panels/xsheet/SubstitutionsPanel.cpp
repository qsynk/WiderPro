// Drawing Substitutions panel and the previous/next substitution commands.

#include "panels/xsheet/SubstitutionsPanel.h"

#include "app/CommandRegistry.h"
#include "app/Theme.h"
#include "core/Document.h"
#include "render/Renderer.h"

#include <QElapsedTimer>
#include <QFile>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLineEdit>
#include <QListWidget>
#include <QPainter>
#include <QScrollBar>
#include <QSet>
#include <QSlider>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>

namespace wp {

// ---------------------------------------------------------------------------
// Shared logic

bool substituteDrawing(Document *doc, const QString &name)
{
    if (!doc || name.isEmpty())
        return false;
    QString why;
    if (!doc->canEditCurrentLayer(&why))
        return false;
    Layer *l = doc->currentLayer();
    if (!l || !l->isDrawingLayer() || !l->findDrawing(name))
        return false;
    int from = 0;
    int to = 0;
    const CellSelection &sel = doc->cellSelection();
    if (!sel.isEmpty() && sel.layers.contains(l->uid)) {
        from = sel.from;
        to = sel.to;
    } else {
        const int frame = doc->currentFrame();
        if (l->drawingNameAt(frame).isEmpty()) {
            from = to = frame;
        } else {
            from = l->exposureStart(frame);
            to = from + l->exposureLength(frame) - 1;
        }
    }
    doc->exposeDrawing(l->uid, from, to, name);
    return true;
}

bool stepSubstitution(Document *doc, int direction)
{
    if (!doc || !doc->canEditCurrentLayer())
        return false;
    Layer *l = doc->currentLayer();
    if (!l || !l->isDrawingLayer())
        return false;
    const QStringList names = l->drawingNames();
    if (names.isEmpty())
        return false;
    const int idx = int(names.indexOf(l->drawingNameAt(doc->currentFrame())));
    int next;
    if (idx < 0)
        next = direction > 0 ? 0 : int(names.size()) - 1;
    else
        next = (idx + (direction > 0 ? 1 : -1) + int(names.size())) % int(names.size());
    return substituteDrawing(doc, names[next]);
}

namespace {

bool hasDrawingLayerCtx(const AppContext &ctx)
{
    Layer *l = ctx.doc ? ctx.doc->currentLayer() : nullptr;
    return l && l->isDrawingLayer() && !l->drawings.empty();
}

QToolButton *makeButton(
    QWidget *parent, const QString &iconName, const QString &text, const QString &tip)
{
    auto *b = new QToolButton(parent);
    b->setAutoRaise(true);
    b->setToolTip(tip);
    if (!iconName.isEmpty() && QFile::exists(QStringLiteral(":/icons/%1.svg").arg(iconName))) {
        b->setIcon(icon(iconName));
    } else {
        b->setText(text);
    }
    return b;
}

} // namespace

namespace {
constexpr int kShown = Qt::UserRole + 1; // The item's icon is up to date
}

// ---------------------------------------------------------------------------
// Panel

DrawingSubstitutionsPanel::DrawingSubstitutionsPanel(const AppContext &ctx, QWidget *parent)
    : QWidget(parent)
    , m_doc(ctx.doc)
{
    auto *v = new QVBoxLayout(this);
    v->setContentsMargins(6, 4, 6, 6);
    v->setSpacing(4);

    auto *bar = new QHBoxLayout;
    bar->setSpacing(2);
    auto *bNew = makeButton(this, QStringLiteral("actions/add"), tr("New"), tr("New Drawing"));
    auto *bDup
        = makeButton(this, QStringLiteral("actions/duplicate"), tr("Dup"), tr("Duplicate Drawing"));
    auto *bRen = makeButton(this, QString(), tr("Rename"), tr("Rename Drawing..."));
    auto *bDel = makeButton(this, QStringLiteral("actions/delete"), tr("Del"), tr("Delete Drawing"));
    auto *bK = makeButton(this, QString(), tr("K"), tr("Mark as Key (K)"));
    auto *bB = makeButton(this, QString(), tr("B"), tr("Mark as Breakdown (B)"));
    auto *bI = makeButton(this, QString(), tr("I"), tr("Mark as In-Between (I)"));
    for (QToolButton *b : { bNew, bDup, bRen, bDel })
        bar->addWidget(b);
    bar->addSpacing(8);
    for (QToolButton *b : { bK, bB, bI })
        bar->addWidget(b);
    bar->addStretch(1);
    m_slider = new QSlider(Qt::Horizontal, this);
    m_slider->setRange(40, 160);
    m_slider->setValue(m_size);
    m_slider->setToolTip(tr("Thumbnail size"));
    v->addLayout(bar);

    m_list = new QListWidget(this);
    m_list->setViewMode(QListView::IconMode);
    m_list->setFlow(QListView::LeftToRight);
    m_list->setWrapping(true);
    m_list->setResizeMode(QListView::Adjust);
    m_list->setMovement(QListView::Static);
    m_list->setSelectionMode(QAbstractItemView::NoSelection);
    m_list->setFrameShape(QFrame::NoFrame);
    m_list->setUniformItemSizes(true);
    m_list->setSpacing(4);
    m_list->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    m_list->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    v->addWidget(m_list, 1);
    v->addWidget(m_slider); // Below: the buttons alone fill a narrow column

    connect(m_list, &QListWidget::itemClicked, this,
        [this](QListWidgetItem *it) { substituteDrawing(m_doc, it->data(Qt::UserRole).toString()); });
    connect(bNew, &QToolButton::clicked, this, &DrawingSubstitutionsPanel::newDrawing);
    connect(bDup, &QToolButton::clicked, this, &DrawingSubstitutionsPanel::duplicateDrawing);
    connect(bRen, &QToolButton::clicked, this, &DrawingSubstitutionsPanel::renameDrawing);
    connect(bDel, &QToolButton::clicked, this, &DrawingSubstitutionsPanel::deleteDrawing);
    connect(bK, &QToolButton::clicked, this, [this]() { toggleMark(DrawingMark::Key); });
    connect(bB, &QToolButton::clicked, this, [this]() { toggleMark(DrawingMark::Breakdown); });
    connect(bI, &QToolButton::clicked, this, [this]() { toggleMark(DrawingMark::InBetween); });
    connect(m_slider, &QSlider::valueChanged, this, &DrawingSubstitutionsPanel::setThumbnailSize);

    m_updateTimer.setSingleShot(true);
    m_updateTimer.setInterval(0);
    connect(&m_updateTimer, &QTimer::timeout, this, &DrawingSubstitutionsPanel::refresh);
    m_thumbTimer.setSingleShot(true);
    m_thumbTimer.setInterval(0);
    connect(&m_thumbTimer, &QTimer::timeout, this, [this] { fillThumbnails(8); });
    connect(m_list->verticalScrollBar(), &QScrollBar::valueChanged, this,
        [this] { m_thumbTimer.start(); });
    auto schedule = [this] { this->schedule(); };
    connect(m_doc, &Document::drawingChanged, this, [this, schedule](Uid layer, const QString &name) {
        if (layer == m_cacheLayer)
            m_cache.remove(name);
        schedule();
    });
    connect(m_doc, &Document::paletteChanged, this, [this, schedule]() {
        m_cache.clear();
        schedule();
    });
    connect(m_doc, &Document::exposureChanged, this, schedule);
    connect(m_doc, &Document::layersChanged, this, schedule);
    connect(m_doc, &Document::layerChanged, this, schedule);
    connect(m_doc, &Document::currentLayerChanged, this, schedule);
    connect(m_doc, &Document::documentReset, this, [this, schedule]() {
        m_cache.clear();
        m_cacheLayer = 0;
        schedule();
    });
    connect(m_doc, &Document::currentFrameChanged, this, [this]() { updateHighlight(); });
    connect(ThemeNotifier::instance(), &ThemeNotifier::themeChanged, this, [this, schedule]() {
        schedule();
    });
    m_dirty = true; // Filled when the panel is first shown
}

void DrawingSubstitutionsPanel::schedule()
{
    m_dirty = true;
    if (isVisible() && !m_updateTimer.isActive())
        m_updateTimer.start();
}

void DrawingSubstitutionsPanel::refresh()
{
    if (!m_dirty || !isVisible())
        return;
    rebuild();
    m_thumbTimer.start();
}

void DrawingSubstitutionsPanel::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    m_updateTimer.start();
}

void DrawingSubstitutionsPanel::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    m_thumbTimer.start();
}

void DrawingSubstitutionsPanel::flush()
{
    if (m_dirty)
        rebuild();
    fillThumbnails(-1);
}

void DrawingSubstitutionsPanel::fillThumbnails(int budgetMs)
{
    if (budgetMs >= 0 && !isVisible())
        return;
    QElapsedTimer timer;
    timer.start();
    const QRect view = m_list->viewport()->rect();
    for (int i = 0; i < m_list->count(); ++i) {
        QListWidgetItem *item = m_list->item(i);
        const QString name = item->data(Qt::UserRole).toString();
        if (item->data(kShown).toBool() && m_cache.contains(name))
            continue;
        if (budgetMs >= 0) {
            const QRect where = m_list->visualItemRect(item);
            if (where.top() > view.bottom())
                break; // The rest is below the view
            if (!where.intersects(view))
                continue;
            if (timer.elapsed() >= budgetMs) {
                m_thumbTimer.start();
                break;
            }
        }
        item->setIcon(QIcon(thumbnail(name)));
        item->setData(kShown, true);
    }
}

int DrawingSubstitutionsPanel::itemCount()
{
    flush();
    return m_list->count();
}

void DrawingSubstitutionsPanel::setThumbnailSize(int size)
{
    size = std::clamp(size, 40, 160);
    if (size == m_size && m_slider->value() == size)
        return;
    m_size = size;
    if (m_slider->value() != size) {
        QSignalBlocker b(m_slider);
        m_slider->setValue(size);
    }
    m_cache.clear();
    rebuild();
    if (isVisible())
        m_thumbTimer.start();
    else
        fillThumbnails(-1);
}

QString DrawingSubstitutionsPanel::exposedName() const
{
    Layer *l = m_doc->currentLayer();
    return l && l->isDrawingLayer() ? l->drawingNameAt(m_doc->currentFrame()) : QString();
}

QPixmap DrawingSubstitutionsPanel::thumbnail(const QString &name)
{
    auto it = m_cache.constFind(name);
    if (it != m_cache.constEnd())
        return it.value();
    Layer *l = m_doc->currentLayer();
    const Drawing *d = l ? l->findDrawing(name) : nullptr;
    if (!d)
        return {};
    const qreal dpr = devicePixelRatioF();
    const QSize px(int(m_size * dpr), int(m_size * dpr));
    QImage img = Renderer::renderThumbnail(*l, *d, m_doc->scene().palettes, px, Qt::white);
    QPixmap pm = QPixmap::fromImage(img);
    pm.setDevicePixelRatio(dpr);
    ++m_renderCount;
    m_cache.insert(name, pm);
    return pm;
}

void DrawingSubstitutionsPanel::rebuild()
{
    m_dirty = false;
    Layer *l = m_doc->currentLayer();
    const Uid uid = l && l->isDrawingLayer() ? l->uid : 0;
    if (uid != m_cacheLayer) {
        m_cache.clear();
        m_cacheLayer = uid;
    }
    const QStringList names = uid ? l->drawingNames() : QStringList();
    const QSet<QString> present(names.cbegin(), names.cend());
    m_cache.removeIf([&](const auto &entry) { return !present.contains(entry.key()); });
    m_list->setUpdatesEnabled(false);
    if (m_list->iconSize().width() != m_size) {
        m_list->setIconSize(QSize(m_size, m_size));
        m_list->setGridSize(QSize(m_size + 14, m_size + 36));
        m_list->clear();
    }
    // Reuse the items: one edit must not rebuild a list of thousands.
    while (m_list->count() > names.size())
        delete m_list->takeItem(m_list->count() - 1);
    for (int i = 0; i < names.size(); ++i) {
        const QString &name = names[i];
        const Drawing *d = l->findDrawing(name);
        QString label = name;
        if (d && d->mark != DrawingMark::None)
            label += QStringLiteral("  ") + drawingMarkShortName(d->mark);
        QListWidgetItem *item = m_list->item(i);
        if (!item) {
            item = new QListWidgetItem;
            item->setTextAlignment(Qt::AlignHCenter | Qt::AlignTop);
            item->setSizeHint(QSize(m_size + 10, m_size + 32));
            m_list->addItem(item);
        }
        if (item->data(Qt::UserRole).toString() != name) {
            item->setData(Qt::UserRole, name);
            item->setData(kShown, false);
            item->setIcon({});
        } else if (!m_cache.contains(name) && item->data(kShown).toBool()) {
            item->setData(kShown, false); // Keep the old picture until the new one is ready
        }
        if (item->text() != label)
            item->setText(label);
    }
    m_list->setUpdatesEnabled(true);
    m_highlighted = -1;
    updateHighlight();
}

void DrawingSubstitutionsPanel::updateHighlight()
{
    if (m_dirty)
        return; // rebuild() calls this again
    const QString cur = exposedName();
    const auto mark = [this](int row, bool on) {
        QListWidgetItem *it = m_list->item(row);
        if (!it)
            return;
        QColor a = Theme::colors().accent;
        a.setAlpha(90);
        it->setBackground(on ? QBrush(a) : QBrush());
        QFont f = it->font();
        f.setBold(on);
        it->setFont(f);
    };
    int row = -1;
    for (int i = 0; i < m_list->count() && row < 0 && !cur.isEmpty(); ++i)
        if (m_list->item(i)->data(Qt::UserRole).toString() == cur)
            row = i;
    if (m_highlighted < 0) { // Unknown after a rebuild: clear them all
        for (int i = 0; i < m_list->count(); ++i)
            if (i != row && m_list->item(i)->font().bold())
                mark(i, false);
    } else if (m_highlighted != row) {
        mark(m_highlighted, false);
    }
    m_highlighted = row;
    if (row < 0)
        return;
    mark(row, true);
    if (isVisible())
        m_list->scrollToItem(m_list->item(row));
}

void DrawingSubstitutionsPanel::newDrawing()
{
    if (m_doc->canEditCurrentLayer())
        m_doc->createDrawing(m_doc->currentLayerUid(), m_doc->currentFrame());
}

void DrawingSubstitutionsPanel::duplicateDrawing()
{
    if (m_doc->canEditCurrentLayer() && !exposedName().isEmpty())
        m_doc->createDrawing(m_doc->currentLayerUid(), m_doc->currentFrame(), true);
}

void DrawingSubstitutionsPanel::renameDrawing()
{
    const QString cur = exposedName();
    if (cur.isEmpty() || !m_doc->canEditCurrentLayer())
        return;
    bool ok = false;
    const QString name = QInputDialog::getText(
        this, tr("Rename Drawing"), tr("Drawing name:"), QLineEdit::Normal, cur, &ok);
    if (ok && !name.trimmed().isEmpty())
        m_doc->renameDrawing(m_doc->currentLayerUid(), cur, name.trimmed());
}

void DrawingSubstitutionsPanel::deleteDrawing()
{
    const QString cur = exposedName();
    if (!cur.isEmpty() && m_doc->canEditCurrentLayer())
        m_doc->deleteDrawing(m_doc->currentLayerUid(), cur);
}

void DrawingSubstitutionsPanel::toggleMark(DrawingMark mark)
{
    const QString cur = exposedName();
    Layer *l = m_doc->currentLayer();
    const Drawing *d = l ? l->findDrawing(cur) : nullptr;
    if (!d || !m_doc->canEditCurrentLayer())
        return;
    m_doc->setDrawingMark(l->uid, cur, d->mark == mark ? DrawingMark::None : mark);
}

WP_REGISTER_PANEL({ "substitutions", QT_TRANSLATE_NOOP("wp::Panels", "Drawing Substitutions"),
    Qt::BottomDockWidgetArea, false, 40, "bottom",
    [](const AppContext &ctx, QWidget *parent) -> QWidget * {
        return new DrawingSubstitutionsPanel(ctx, parent);
    } })

WP_REGISTER_COMMAND({ "drawing.prevSubstitution",
    QT_TRANSLATE_NOOP("wp::Commands", "Previous Drawing Substitution"), "Drawing", 400, "[",
    [](const AppContext &ctx) { stepSubstitution(ctx.doc, -1); }, hasDrawingLayerCtx })
WP_REGISTER_COMMAND({ "drawing.nextSubstitution",
    QT_TRANSLATE_NOOP("wp::Commands", "Next Drawing Substitution"), "Drawing", 410, "]",
    [](const AppContext &ctx) { stepSubstitution(ctx.doc, 1); }, hasDrawingLayerCtx })

} // namespace wp
