#include "core/rig/Rig.h"
#include "app/space/SpaceDoc.h"
#include "panels/timeline/SoundRows.h"
#include "panels/layers/InstanceThumbnail.h"
#include "widgets/KeyUtil.h"
#include "panels/timeline/TimelinePanel.h"
#include "panels/timeline/CelClipboard.h"
#include "panels/timeline/MultiFrame.h"
#include "panels/timesheet/TimesheetOps.h"
#include <memory>
#include <QFontInfo>
#include <QPushButton>
#include "core/CelTiming.h"
#include "core/Timesheet.h"
#include "widgets/OptionsForm.h"

#include "app/ActionManager.h"
#include "panels/CelPreview.h"
#include "panels/timeline/CelThumbs.h"
#include "widgets/kit/Kit.h"
#include <QHelpEvent>
#include <QToolTip>
#include "app/PlaybackController.h"
#include "app/sound/SoundPlayer.h"
#include "app/Preferences.h"
#include "app/Theme.h"

#include <QContextMenuEvent>
#include <QDateTime>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPolygonF>
#include <QResizeEvent>
#include <QScrollBar>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <functional>
#include <set>

namespace wp {

namespace {

QColor withAlpha(QColor c, int alpha)
{
    c.setAlpha(alpha);
    return c;
}

bool drawIcon(QPainter &p, const QString &name, const QRect &r)
{
    const QIcon ic = icon(name);
    if (ic.isNull())
        return false;
    ic.paint(&p, r, Qt::AlignCenter);
    return true;
}

// Interpolation of the keyframe at `frame` (first animated channel that has one).
Interpolation keyInterpolation(const LayerTransform &t, int frame)
{
    for (const AnimatedValue &v : t.channels)
        if (const Keyframe *k = v.key(frame))
            return k->interp;
    return Interpolation::Smooth;
}

void drawKeyShape(QPainter &p, const QPointF &c, Interpolation interp, double r, const QColor &fill)
{
    p.setBrush(fill);
    p.setPen(QPen(fill.darker(160), 1));
    switch (interp) {
    case Interpolation::Smooth:
        p.drawPolygon(QPolygonF({ c + QPointF(0, -r), c + QPointF(r, 0), c + QPointF(0, r),
            c + QPointF(-r, 0) }));
        break;
    case Interpolation::Linear:
        p.drawPolygon(QPolygonF({ c + QPointF(0, -r), c + QPointF(r, r * 0.8),
            c + QPointF(-r, r * 0.8) }));
        break;
    case Interpolation::Constant:
        p.drawRect(QRectF(c.x() - r * 0.75, c.y() - r * 0.75, r * 1.5, r * 1.5));
        break;
    }
}

QColor markColor(DrawingMark m)
{
    switch (m) {
    case DrawingMark::Key:
        return QColor(255, 150, 40);
    case DrawingMark::Breakdown:
        return QColor(70, 140, 230);
    case DrawingMark::InBetween:
        return QColor(150, 150, 160);
    default:
        return QColor();
    }
}

// Runs fn(layer, from, to) for each unlocked drawing layer of the selection, as one undo step.
template <typename Fn> void forSelectedDrawingLayers(Document *doc, const QString &text, Fn fn)
{
    const CellSelection sel = doc->effectiveCellSelection();
    doc->beginMacro(text);
    for (Uid uid : sel.layers) {
        Layer *l = doc->scene().findLayer(uid);
        if (l && l->isDrawingLayer() && !l->isEffectivelyLocked())
            fn(l, sel.from, sel.to);
    }
    doc->endMacro();
}

const QColor kTagColors[] = { QColor(224, 93, 93), QColor(232, 145, 58), QColor(224, 192, 64),
    QColor(95, 184, 106), QColor(63, 182, 176), QColor(76, 143, 224), QColor(155, 111, 224),
    QColor(224, 111, 174) };

} // namespace

TimelineView::TimelineView(Document *doc, PlaybackController *playback, QWidget *parent)
    : QWidget(parent)
    , m_doc(doc)
    , m_playback(playback)
{
    setFocusPolicy(Qt::StrongFocus);
    setMouseTracking(true);
    m_rowHeight = std::clamp(Preferences::instance()->value("timeline/rowHeight", 36).toInt(), 22, 96);
    loadOptions();
    m_thumbs = new CelThumbs(doc, this);
    connect(m_thumbs, &CelThumbs::ready, this, &TimelineView::updateRow);
    setMinimumHeight(rulerHeight() + 36 + kScrollBar);
    setAttribute(Qt::WA_OpaquePaintEvent);

    m_vbar = new QScrollBar(Qt::Vertical, this);
    m_hbar = new QScrollBar(Qt::Horizontal, this);
    connect(m_vbar, &QScrollBar::valueChanged, this, [this]() { update(); });
    connect(m_hbar, &QScrollBar::valueChanged, this, [this]() { update(); });

    m_editor = new QLineEdit(this);
    m_editor->hide();
    m_editor->installEventFilter(this);
    connect(m_editor, &QLineEdit::editingFinished, this, [this]() { endEdit(true); });

    connect(ThemeNotifier::instance(), &ThemeNotifier::themeChanged, this, [this]() { update(); });

    if (!m_doc)
        return;
    connect(m_doc, &Document::documentReset, this, [this]() {
        if (m_card)
            m_card->dismiss();
        cancelInteraction();
        rebuild();
    });
    connect(m_doc, &Document::layersChanged, this, &TimelineView::rebuild);
    m_soundRows = new SoundRows(this, doc);
    connect(doc, &Document::soundChanged, this, [this] { updateScrollRanges(); update(); });
    connect(m_doc, &Document::marksChanged, this, [this]() { update(0, 0, width(), rulerHeight()); });
    connect(m_doc, &Document::timesheetChanged, this, [this]() { update(0, 0, width(), rulerHeight()); });
    connect(m_doc, &Document::viewOptionsChanged, this, [this]() {
        update();
        if (m_hideShyApplied != m_doc->viewOptions().hideShyLayers) {
            m_hideShyApplied = m_doc->viewOptions().hideShyLayers;
            rebuild();
        }
    });
    connect(m_doc, &Document::layerChanged, this, [this](Uid uid) {
        if (m_hideShyApplied) {
            const Layer *l = m_doc->layer(uid);
            const auto it = m_shy.constFind(uid);
            if (l && (it == m_shy.constEnd() || *it != l->shy)) {
                rebuild();
                return;
            }
        }
        updateRow(uid);
    });
    connect(m_doc, &Document::exposureChanged, this, &TimelineView::updateRow);
    connect(m_doc, &Document::drawingChanged, this,
        [this](Uid uid, const QString &) { updateRow(uid); });
    connect(m_doc, &Document::sceneSettingsChanged, this, [this]() {
        updateScrollRanges();
        update();
    });
    connect(m_doc, &Document::currentFrameChanged, this, [this](int f) {
        if (m_follow || !(m_playback && m_playback->isPlaying()))
            ensureFrameVisible(f);
        update();
    });
    connect(m_doc, &Document::currentLayerChanged, this, [this](Uid uid) {
        ensureLayerVisible(uid);
        update();
    });
    connect(m_doc, &Document::cellSelectionChanged, this, [this]() { update(); });
    if (m_playback)
        connect(m_playback, &PlaybackController::settingsChanged, this, [this]() { update(); });
    rebuild();
}

// ---------------------------------------------------------------------------
// Model / geometry

void TimelineView::rebuild()
{
    m_rows.clear();
    m_rowIndex.clear();
    m_shy.clear();
    if (m_doc) {
        const bool hideShy = m_doc->viewOptions().hideShyLayers;
        m_hideShyApplied = hideShy;
        if (hideShy)
            m_doc->scene().forEachLayer([this](Layer *l) { m_shy.insert(l->uid, l->shy); });
        const QVector<Layer *> layers = m_doc->scene().layersInOrder(true);
        for (Layer *l : layers) {
            // Shy layers (and everything inside a shy group) are left out.
            if (hideShy) {
                bool shy = false;
                for (const Layer *a = l; a && a->parent; a = a->parent)
                    shy = shy || a->shy;
                if (shy)
                    continue;
            }
            m_rowIndex.insert(l->uid, int(m_rows.size()));
            m_rows.push_back(l);
        }
    }
    if (m_layerDragActive || m_drag == Drag::Layer)
        cancelInteraction();
    if (m_editMode != EditMode::None && (!m_doc || !m_doc->scene().findLayer(m_editLayer)))
        endEdit(false);
    updateScrollRanges();
    update();
}

void TimelineView::cancelInteraction()
{
    endEdit(false);
    m_drag = Drag::None;
    m_layerDragActive = false;
    m_dropValid = false;
    m_dragDelta = 0;
    m_anchorRow = m_anchorFrame = -1;
}

Layer *TimelineView::layerAtRow(int row) const
{
    return row >= 0 && row < m_rows.size() ? m_rows[row] : nullptr;
}

QRect TimelineView::gridViewport() const
{
    return QRect(m_treeWidth, rulerHeight(), std::max(0, width() - m_treeWidth - kScrollBar),
        std::max(0, height() - rulerHeight() - kScrollBar));
}

QRect TimelineView::treeViewport() const
{
    return QRect(0, rulerHeight(), m_treeWidth, std::max(0, height() - rulerHeight() - kScrollBar));
}

int TimelineView::frameX(int frame) const
{
    return gridViewport().left() + frame * m_frameWidth - m_hbar->value();
}

int TimelineView::frameAtX(int x) const
{
    return (x - gridViewport().left() + m_hbar->value()) / m_frameWidth
        - (x - gridViewport().left() + m_hbar->value() < 0 ? 1 : 0);
}

int TimelineView::rowAtY(int y) const
{
    const int v = y - rulerHeight() + m_vbar->value();
    return v < 0 ? -1 : v / m_rowHeight;
}

int TimelineView::clampRow(int row) const
{
    return std::clamp(row, 0, std::max(0, rowCount() - 1));
}

int TimelineView::clampFrame(int frame) const
{
    const int n = m_doc ? m_doc->scene().frameCount : 1;
    return std::clamp(frame, 0, std::max(0, n - 1));
}

QRect TimelineView::cellRect(int row, int frame) const
{
    return QRect(frameX(frame), rulerHeight() + row * m_rowHeight - m_vbar->value(), m_frameWidth,
        m_rowHeight);
}

QPoint TimelineView::treeRowCenter(int row) const
{
    return QPoint(m_treeWidth / 2, rulerHeight() + row * m_rowHeight - m_vbar->value() + m_rowHeight / 2);
}

bool TimelineView::cellAt(const QPoint &pos, int *row, int *frame) const
{
    if (!gridViewport().contains(pos) || !m_doc)
        return false;
    const int r = rowAtY(pos.y());
    const int f = frameAtX(pos.x());
    if (r < 0 || r >= rowCount() || f < 0 || f >= m_doc->scene().frameCount)
        return false;
    if (row)
        *row = r;
    if (frame)
        *frame = f;
    return true;
}

void TimelineView::setFrameWidth(int w)
{
    w = std::clamp(w, 6, 40);
    if (w == m_frameWidth)
        return;
    // Keep the frame at the left edge of the viewport stable.
    const double leftFrame = double(m_hbar->value()) / m_frameWidth;
    m_frameWidth = w;
    updateScrollRanges();
    m_hbar->setValue(int(leftFrame * w));
    update();
    emit frameWidthChanged(w);
}

void TimelineView::setSecond()
{
    m_second = true;
    m_treeWidth = 0;
    m_follow = false;
    if (m_doc) {
        // It stays where it is put: the playhead does not drag it along.
        disconnect(m_doc, &Document::currentFrameChanged, this, nullptr);
        connect(m_doc, &Document::currentFrameChanged, this, [this] { update(); });
    }
    updateScrollRanges();
    update();
}

int TimelineView::firstShownFrame() const
{
    return m_hbar->value() / m_frameWidth;
}

void TimelineView::showFrom(int frame)
{
    updateScrollRanges();
    m_hbar->setValue(frame * m_frameWidth);
    setProperty("wpPlaced", true);
}

void TimelineView::updateScrollRanges()
{
    layoutScrollBars();
    const QRect gv = gridViewport();
    const int frames = m_doc ? m_doc->scene().frameCount : 0;
    const int rows = rowCount() + (m_soundRows ? m_soundRows->count() : 0);
    m_vbar->setRange(0, std::max(0, rows * m_rowHeight - gv.height()));
    m_vbar->setPageStep(std::max(1, gv.height()));
    m_vbar->setSingleStep(m_rowHeight);
    m_hbar->setRange(0, std::max(0, (frames + 8) * m_frameWidth - gv.width()));
    m_hbar->setPageStep(std::max(1, gv.width()));
    m_hbar->setSingleStep(m_frameWidth * 2);
}

void TimelineView::layoutScrollBars()
{
    m_vbar->setGeometry(width() - kScrollBar, rulerHeight(), kScrollBar,
        std::max(0, height() - rulerHeight() - kScrollBar));
    m_hbar->setGeometry(m_treeWidth, height() - kScrollBar,
        std::max(0, width() - m_treeWidth - kScrollBar), kScrollBar);
}

void TimelineView::resizeEvent(QResizeEvent *e)
{
    QWidget::resizeEvent(e);
    updateScrollRanges();
}

void TimelineView::ensureFrameVisible(int frame)
{
    const QRect gv = gridViewport();
    if (gv.width() <= 0)
        return;
    const int x = frameX(frame);
    if (x < gv.left() || x + m_frameWidth > gv.right() + 1)
        m_hbar->setValue(frame * m_frameWidth - gv.width() / 4);
}

void TimelineView::ensureLayerVisible(Uid layer)
{
    const int row = rowOfLayer(layer);
    const int height = gridViewport().height();
    if (row < 0 || height <= 0)
        return;
    const int top = row * m_rowHeight;
    if (top < m_vbar->value())
        m_vbar->setValue(top);
    else if (top + m_rowHeight > m_vbar->value() + height)
        m_vbar->setValue(top + m_rowHeight - height);
}

void TimelineView::updateRow(Uid uid)
{
    const int row = rowOfLayer(uid);
    if (row < 0)
        return update();
    update(QRect(0, rulerHeight() + row * m_rowHeight - m_vbar->value(), width(), m_rowHeight));
}

int TimelineView::rulerHeight() const
{
    return kit::px(30);
}

void TimelineView::setRowHeight(int height)
{
    height = std::clamp(height, 22, 96);
    if (height == m_rowHeight)
        return;
    m_rowHeight = height;
    Preferences::instance()->setValue("timeline/rowHeight", height);
    updateScrollRanges();
    update();
    emit rowHeightChanged(height);
}

TimelineView::RowRects TimelineView::rowRects(int row, const Layer *l) const
{
    RowRects r;
    const int y = rulerHeight() + row * m_rowHeight - m_vbar->value();
    const int s = kit::px(16);
    const int mid = y + (m_rowHeight - s) / 2;
    const int x = 6 + l->depth() * kit::px(14);
    r.tag = QRect(0, y + 1, 4, m_rowHeight - 2);
    r.arrow = QRect(x, y, kit::px(14), m_rowHeight);
    // Only what can be opened has an arrow; other rows start further left.
    const int left = l->isContainer() ? r.arrow.right() + 2 : x + 2;
    r.icon = QRect(left, mid, s, s);
    int next = r.icon.right() + 5;
    if ((l->isDrawingLayer() || hasOwnThumbnail(*l)) && m_rowHeight >= 32) {
        const int h = m_rowHeight - 6;
        r.thumb = QRect(next, y + 3, h * 4 / 3, h);
        next = r.thumb.right() + 6;
    }
    r.eye = QRect(m_treeWidth - s - 8, mid, s, s);
    r.lock = r.eye.translated(-s - 5, 0);
    r.name = QRect(next, y, std::max(10, r.lock.left() - 4 - next), m_rowHeight);
    return r;
}

// ---------------------------------------------------------------------------
// Painting

void TimelineView::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    const ThemeColors &c = Theme::colors();
    p.fillRect(rect(), c.window);
    if (!m_doc)
        return;
    p.setFont(font());
    paintGrid(p);
    if (!m_second)
        paintTree(p);
    m_soundRows->paint(p);
    paintRuler(p);
    p.fillRect(QRect(0, 0, m_treeWidth, rulerHeight()), c.window);
    if (!m_second)
        kit::drawLabel(p, QRectF(12, 0, m_treeWidth - 24, rulerHeight()),
        m_doc->pages().size() < 2 && !m_doc->scene().symbol ? tr("Layers") : m_doc->scene().timelineName, c.textDim);
    // Where the scroll bars meet
    p.fillRect(QRect(0, height() - kScrollBar, m_treeWidth, kScrollBar), c.window);
    p.fillRect(QRect(width() - kScrollBar, height() - kScrollBar, kScrollBar, kScrollBar), c.window);
}

void TimelineView::paintTree(QPainter &p) const
{
    const ThemeColors &c = Theme::colors();
    const QRect tv = treeViewport();
    p.save();
    p.setClipRect(tv);
    p.fillRect(tv, c.window);
    const int first = std::max(0, m_vbar->value() / m_rowHeight);
    const int last = std::min(rowCount() - 1, (m_vbar->value() + tv.height()) / m_rowHeight);
    for (int row = first; row <= last; ++row) {
        const Layer *l = m_rows[row];
        const int y = tv.top() + row * m_rowHeight - m_vbar->value();
        const QRect rr(0, y, m_treeWidth - 1, m_rowHeight - 1);
        const bool current = l->uid == m_doc->currentLayerUid();
        p.fillRect(rr, current ? kit::selected() : (row == m_hoverRow ? kit::hover() : c.panel));
        const RowRects r = rowRects(row, l);
        if (l->tagColor.isValid())
            p.fillRect(r.tag, l->tagColor);
        p.setOpacity(l->visible ? 1.0 : 0.45);

        if (l->isContainer()) {
            p.setRenderHint(QPainter::Antialiasing);
            p.setPen(QPen(c.text, 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p.setBrush(Qt::NoBrush);
            const QPointF m = QRectF(r.arrow).center();
            if (l->expanded)
                p.drawPolyline(QPolygonF({ m + QPointF(-3.5, -1.5), m + QPointF(0, 2), m + QPointF(3.5, -1.5) }));
            else
                p.drawPolyline(QPolygonF({ m + QPointF(-1.5, -3.5), m + QPointF(2, 0), m + QPointF(-1.5, 3.5) }));
            p.setRenderHint(QPainter::Antialiasing, false);
        }
        // What the layer is: painted, lines, folder, peg, effects...
        QString iconName = QStringLiteral("actions/layer-group");
        if (l->isDrawingLayer())
            iconName = l->artMode[size_t(int(m_doc->currentArtLayer()))] == ArtMode::Bitmap
                ? QStringLiteral("actions/bitmap")
                : QStringLiteral("actions/vector");
        else if (l->type == LayerType::Peg)
            iconName = QStringLiteral("actions/layer-peg");
        else if (l->type == LayerType::Adjustment)
            iconName = QStringLiteral("layers/adjustment");
        else if (l->type == LayerType::Generator)
            iconName = QStringLiteral("layers/generator");
        else if (l->type == LayerType::Instance)
            iconName = QStringLiteral("symbols/symbol");
        drawIcon(p, iconName, r.icon);
        if (!r.thumb.isNull()) {
            const QString name = l->drawingNameAt(m_doc->currentFrame());
            const QPixmap pm = m_thumbs->get(l, name, r.thumb.size());
            p.fillRect(r.thumb, pm.isNull() ? c.base : QColor(250, 250, 249));
            if (!pm.isNull())
                p.drawPixmap(r.thumb.topLeft(), pm);
            p.setPen(c.border);
            p.setBrush(Qt::NoBrush);
            p.drawRect(r.thumb.adjusted(0, 0, -1, -1));
        }
        if (!(m_editMode == EditMode::LayerName && m_editLayer == l->uid))
            kit::drawLabel(p, r.name, l->name, c.text);
        p.setOpacity(1.0);
        // The usual state is quiet: only what differs stands out.
        p.setOpacity(l->visible ? 0.55 : 1.0);
        drawIcon(p, l->visible ? QStringLiteral("actions/eye") : QStringLiteral("actions/eye-off"), r.eye);
        p.setOpacity(l->locked ? 1.0 : (current || row == m_hoverRow ? 0.55 : 0.18));
        drawIcon(p, l->locked ? QStringLiteral("actions/lock") : QStringLiteral("actions/unlock"), r.lock);
        p.setOpacity(1.0);
    }
    // Drop indicator
    if (m_layerDragActive && m_dropValid) {
        const int row = rowOfLayer(m_dropTarget);
        if (row >= 0) {
            const Layer *t = m_rows[row];
            const int y = tv.top() + row * m_rowHeight - m_vbar->value();
            p.setBrush(Qt::NoBrush);
            if (m_dropPos == DropPos::Into) {
                p.setPen(QPen(c.accent, 2));
                p.drawRoundedRect(QRect(2, y + 1, m_treeWidth - 6, m_rowHeight - 3), 4, 4);
            } else {
                const int x = 6 + (m_dropPos == DropPos::Below && t->isContainer() && t->expanded
                                          && !t->children.empty()
                                      ? t->depth() + 1
                                      : t->depth())
                        * 14;
                const int ly = m_dropPos == DropPos::Above ? y : y + m_rowHeight - 1;
                p.setPen(QPen(c.accent, 2));
                p.drawLine(x, ly, m_treeWidth - 6, ly);
                p.setBrush(c.accent);
                p.drawEllipse(QPoint(x, ly), 3, 3);
            }
        }
    }
    p.setPen(c.border);
    p.drawLine(m_treeWidth - 1, tv.top(), m_treeWidth - 1, tv.bottom());
    p.restore();
}

// One drawing and how long it is held.
void TimelineView::paintCel(
    QPainter &p, const Layer *l, const QString &name, int from, int to, int y) const
{
    const ThemeColors &c = Theme::colors();
    const int fw = m_frameWidth;
    const int x0 = frameX(from), x1 = frameX(to + 1);
    const QRectF block(x0 + 1, y + 1.5, x1 - x0 - 2, m_rowHeight - 4);
    const Drawing *d = l->findDrawing(name);
    p.setRenderHint(QPainter::Antialiasing);
    QPainterPath shape;
    shape.addRoundedRect(block, 4, 4);
    p.setPen(Qt::NoPen);
    p.setBrush(c.exposure);
    p.setOpacity(l->visible ? 1.0 : 0.5);
    p.drawPath(shape);

    // The drawing itself, when there is room to recognise it.
    double textLeft = block.left() + 3;
    if (m_pictures && m_rowHeight >= 32 && block.width() >= 24) {
        const QSize size(int(block.height() * 4 / 3), int(block.height()));
        const QPixmap pm = m_thumbs->get(l, name, size, from);
        p.save();
        p.setClipPath(shape, Qt::IntersectClip);
        const QRectF where(block.left(), block.top(), std::min(block.width(), double(size.width())), size.height());
        p.fillRect(where, QColor(250, 250, 249));
        if (!pm.isNull()) {
            // A narrow cell shows the middle of the picture.
            const double cut = (size.width() - where.width()) / 2;
            const double dpr = pm.devicePixelRatio();
            p.drawPixmap(where, pm, QRectF(cut * dpr, 0, where.width() * dpr, size.height() * dpr));
        }
        p.restore();
        textLeft = where.right() + 4;
        if (textLeft + 10 > block.right()) {
            textLeft = -1; // No room beside it: a small label on the picture
            if (fw >= 12) {
                const QString shown = p.fontMetrics().elidedText(name, Qt::ElideRight, int(block.width()) - 6);
                const QRectF tag(block.left() + 1, block.bottom() - 12,
                    p.fontMetrics().horizontalAdvance(shown) + 5, 12);
                p.setBrush(QColor(20, 20, 22, 190));
                p.drawRoundedRect(tag, 3, 3);
                p.setPen(Qt::white);
                p.drawText(tag, Qt::AlignCenter, shown);
            }
        }
    }
    if (textLeft >= 0 && fw >= 10) {
        const QRectF room(textLeft, block.top(), block.right() - textLeft - 2, block.height());
        const QColor ink = c.exposure.lightness() < 128 ? QColor(236, 238, 242) : QColor(30, 30, 32);
        bool number = false;
        name.toInt(&number);
        if (number && p.fontMetrics().horizontalAdvance(name) > room.width()) {
            // In a narrow cell a number gets smaller; three dots would say nothing.
            p.save();
            QFont small = p.font();
            const int wide = p.fontMetrics().horizontalAdvance(name);
            const double shrink = std::min(1.0, (block.width() - 1) / wide);
            small.setPixelSize(std::max(7, int(QFontInfo(small).pixelSize() * shrink)));
            p.setFont(small);
            p.setPen(ink);
            p.drawText(block, Qt::AlignCenter, name);
            p.restore();
        } else {
            kit::drawLabel(p, room, name, ink);
        }
        const double lineFrom = textLeft + p.fontMetrics().horizontalAdvance(name) + 6;
        const QRect length = celParts(rowOfLayer(l->uid), l, from, to).length;
        const double lineTo = length.isEmpty() ? block.right() - 6 : length.left() - 3;
        if (to > from && lineFrom < lineTo) {
            p.setPen(QPen(withAlpha(c.text, 70), 1));
            p.drawLine(QPointF(lineFrom, block.center().y()), QPointF(lineTo, block.center().y()));
        }
        if (!length.isEmpty()) {
            p.setPen(withAlpha(c.text, 150));
            p.drawText(length.adjusted(0, 0, -3, 0), Qt::AlignRight | Qt::AlignVCenter,
                QString::number(to - from + 1));
        }
    }
    p.setOpacity(1.0);
    if (d) {
        const QColor mark = markColor(d->mark);
        if (mark.isValid()) {
            // Key, breakdown and in-between as a coloured edge: seen at any zoom.
            p.save();
            p.setClipPath(shape, Qt::IntersectClip);
            p.fillRect(QRectF(block.left(), block.top(), block.width(), 3), mark);
            p.restore();
        }
        if (d->retake) {
            const QRectF badge(x0 + fw - 12, y + m_rowHeight - 14, 11, 11);
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(210, 40, 60));
            p.drawRoundedRect(badge, 3, 3);
            QFont f = p.font();
            f.setPixelSize(8);
            f.setBold(true);
            p.save();
            p.setFont(f);
            p.setPen(Qt::white);
            p.drawText(badge, Qt::AlignCenter, QStringLiteral("R"));
            p.restore();
        }
    }
    // Where the in-betweens are planned: dots on the held frames.
    if (to > from && !l->charts.isEmpty()) {
        p.setPen(QPen(c.window, 1));
        p.setBrush(c.warning);
        const double r = std::clamp(fw / 2.0 - 2, 2.0, 3.5);
        for (int f : plannedFrames(l, from, to))
            p.drawEllipse(QPointF(frameX(f) + fw / 2.0, block.bottom() - r - 2), r, r);
    }
    // A note of this cel: a folded corner.
    if (l->cellNotes.contains(from)) {
        QPainterPath corner;
        corner.moveTo(block.topRight());
        corner.lineTo(block.topRight() + QPointF(-8, 0));
        corner.lineTo(block.topRight() + QPointF(0, 8));
        p.save();
        p.setClipPath(shape, Qt::IntersectClip);
        p.fillPath(corner, c.warning);
        p.restore();
    }
    p.setRenderHint(QPainter::Antialiasing, false);
}

void TimelineView::paintGrid(QPainter &p) const
{
    const ThemeColors &c = Theme::colors();
    const QRect gv = gridViewport();
    if (gv.width() <= 0 || gv.height() <= 0)
        return;
    const Scene &scene = m_doc->scene();
    const int frames = scene.frameCount;
    const int fw = m_frameWidth;
    p.save();
    p.setClipRect(gv);
    p.fillRect(gv, c.window);

    const int f0 = std::max(0, m_hbar->value() / fw);
    const int f1 = std::min(frames - 1, (m_hbar->value() + gv.width()) / fw);
    const int r0 = std::max(0, m_vbar->value() / m_rowHeight);
    const int r1 = std::min(rowCount() - 1, (m_vbar->value() + gv.height()) / m_rowHeight);

    // Seconds take turns in two shades, so time can be read without counting.
    const int second = std::max(1, int(std::lround(scene.fps)));
    const int endX = frameX(frames);
    const int rowsBottom
        = std::min(gv.bottom(), gv.top() + rowCount() * m_rowHeight - m_vbar->value());
    for (int s = f0 / second; s * second <= f1; ++s) {
        const int x0 = frameX(s * second), x1 = std::min(frameX((s + 1) * second), endX);
        p.fillRect(QRect(x0, gv.top(), x1 - x0, std::max(0, rowsBottom - gv.top())),
            s % 2 ? c.panel : c.panelAlt);
    }
    const Uid curLayer = m_doc->currentLayerUid();
    for (int row = r0; row <= r1; ++row) {
        const int y = gv.top() + row * m_rowHeight - m_vbar->value();
        if (m_rows[row]->uid == curLayer)
            p.fillRect(QRect(gv.left(), y, std::min(endX, gv.right() + 1) - gv.left(), m_rowHeight - 1),
                withAlpha(c.accent, 22));
        p.fillRect(QRect(gv.left(), y + m_rowHeight - 1, gv.width(), 1), c.window);
    }
    for (int f = f0; f <= f1 + 1; ++f) {
        const bool major = f % second == 0;
        if (fw < 9 && !major)
            continue;
        const int x = frameX(f);
        p.setPen(withAlpha(c.window, major ? 255 : 130));
        p.drawLine(x, gv.top(), x, std::max(rowsBottom, gv.top()));
    }
    // Current frame column
    if (m_doc->currentFrame() >= f0 && m_doc->currentFrame() <= f1)
        p.fillRect(QRect(frameX(m_doc->currentFrame()), gv.top(), fw, gv.height()),
            withAlpha(c.accent, 34));

    // Selection
    const CellSelection &sel = m_doc->cellSelection();
    const int delta = m_drag == Drag::MoveCells ? m_dragDelta : 0;
    const int rowDelta = m_drag == Drag::MoveCells ? m_dragRows : 0;
    if (!sel.isEmpty()) {
        for (Uid uid : sel.layers) {
            const int row = rowOfLayer(uid);
            if (row < r0 || row > r1)
                continue;
            const int y = gv.top() + row * m_rowHeight - m_vbar->value();
            const QRect sr(frameX(sel.from), y, (sel.to - sel.from + 1) * fw, m_rowHeight);
            p.fillRect(sr, withAlpha(c.accent, 55));
        }
    }

    // Frames edited together
    if (multiframe::isOn(*m_doc))
        if (const CellSelection range = multiframe::cells(*m_doc); !range.isEmpty()) {
            const int row = rowOfLayer(range.layers.first());
            if (row >= r0 && row <= r1) {
                const int y = gv.top() + row * m_rowHeight - m_vbar->value();
                p.fillRect(QRect(frameX(range.from), y, (range.to - range.from + 1) * fw,
                               m_rowHeight - 1),
                    withAlpha(c.warning, 45));
            }
        }

    // Fill handle
    if (const QRect fh = fillHandleRect(); !fh.isEmpty() && m_drag != Drag::MoveCells) {
        p.setPen(QPen(c.panel, 1));
        p.setBrush(c.accent);
        p.drawRect(fh);
        if (m_drag == Drag::FillHandle && m_fillTo > sel.to) {
            for (Uid uid : sel.layers) {
                const int row = rowOfLayer(uid);
                if (row < r0 || row > r1)
                    continue;
                const int y = gv.top() + row * m_rowHeight - m_vbar->value();
                p.setPen(QPen(c.accent, 1, Qt::DashLine));
                p.setBrush(withAlpha(c.accent, 30));
                p.drawRect(QRect(frameX(sel.to + 1), y, (m_fillTo - sel.to) * fw, m_rowHeight - 1));
            }
        }
    }
    if (m_drag == Drag::RippleEdge) {
        const int row = rowOfLayer(m_rippleLayer);
        if (row >= r0 && row <= r1) {
            const int y = gv.top() + row * m_rowHeight - m_vbar->value();
            p.setPen(QPen(c.accent, 2));
            p.drawLine(frameX(m_rippleEnd + 1), y, frameX(m_rippleEnd + 1), y + m_rowHeight - 1);
        }
    }

    if (m_drag == Drag::StartEdge) {
        const int row = rowOfLayer(m_rippleLayer);
        if (row >= r0 && row <= r1)
            p.fillRect(QRect(frameX(m_newStart) - 1, gv.top() + row * m_rowHeight - m_vbar->value(), 2,
                           m_rowHeight - 1),
                c.accent);
    }

    // Exposure + keyframes
    QFont nameFont = font();
    nameFont.setPixelSize(kit::px(10));
    p.setFont(nameFont);
    for (int row = r0; row <= r1; ++row) {
        const Layer *l = m_rows[row];
        const int y = gv.top() + row * m_rowHeight - m_vbar->value();
        if (l->isDrawingLayer()) {
            const int n = int(l->exposure.size());
            int f = f0;
            while (f <= f1 && f < n) {
                const QString &name = l->exposure[f];
                int s = f;
                while (s > 0 && l->exposure[s - 1] == name)
                    --s;
                int e = f;
                while (e + 1 < n && l->exposure[e + 1] == name)
                    ++e;
                if (!name.isEmpty())
                    paintCel(p, l, name, s, e, y);
                f = e + 1;
            }
        }
        // Keyframes
        QList<int> keys = rig::keys(*l);
        if (!l->generator.tracks.isEmpty()) { // 3D poses and places
            for (const int k : space::keyFrames(*l))
                if (!keys.contains(k))
                    keys << k;
        }
        if (!keys.isEmpty()) {
            p.setRenderHint(QPainter::Antialiasing, true);
            const double cy = l->isDrawingLayer() ? y + m_rowHeight - 6.0 : y + m_rowHeight / 2.0;
            const double rad = std::min(4.5, fw / 2.0 - 1.0);
            for (int k : keys) {
                if (k < f0 || k > f1)
                    continue;
                if (m_drag == Drag::MoveKey && l->uid == m_keyLayer && k == m_keyFrom)
                    continue;
                drawKeyShape(p, QPointF(frameX(k) + fw / 2.0, cy), keyInterpolation(l->transform, k),
                    std::max(2.5, rad), c.keyframe);
            }
            p.setRenderHint(QPainter::Antialiasing, false);
        }
    }
    // Selection outline (and move ghost)
    if (!sel.isEmpty()) {
        for (Uid uid : sel.layers) {
            const int row = rowOfLayer(uid);
            if (row < r0 || row > r1)
                continue;
            const int y = gv.top() + row * m_rowHeight - m_vbar->value();
            p.setBrush(Qt::NoBrush);
            const bool moving = delta || rowDelta;
            p.setPen(QPen(c.accent, moving ? 1 : 1.5, moving ? Qt::DotLine : Qt::SolidLine));
            p.drawRect(QRect(frameX(sel.from), y, (sel.to - sel.from + 1) * fw, m_rowHeight - 1));
            if (moving) {
                p.setPen(QPen(c.accent, 2));
                p.setBrush(withAlpha(c.accent, 50));
                p.drawRect(QRect(frameX(sel.from + delta), y + rowDelta * m_rowHeight,
                    (sel.to - sel.from + 1) * fw, m_rowHeight - 1));
            }
        }
    }
    if (m_drag == Drag::MoveKey) {
        const int row = rowOfLayer(m_keyLayer);
        if (row >= 0) {
            const int y = gv.top() + row * m_rowHeight - m_vbar->value();
            const Layer *l = m_rows[row];
            const double cy = l->isDrawingLayer() ? y + m_rowHeight - 6.0 : y + m_rowHeight / 2.0;
            p.setRenderHint(QPainter::Antialiasing, true);
            drawKeyShape(p, QPointF(frameX(m_keyFrom + m_dragDelta) + fw / 2.0, cy),
                keyInterpolation(l->transform, m_keyFrom), 4.5, c.accent);
            p.setRenderHint(QPainter::Antialiasing, false);
        }
    }
    // Playhead line
    const int cur = m_doc->currentFrame();
    p.setPen(QPen(withAlpha(c.accent, 150), 1));
    p.drawLine(frameX(cur), gv.top(), frameX(cur), gv.bottom());
    p.drawLine(frameX(cur + 1), gv.top(), frameX(cur + 1), gv.bottom());
    // Scene end marker
    p.fillRect(QRect(endX - 1, gv.top(), 2, gv.height()), c.warning);
    p.restore();
}

void TimelineView::setReadyFrames(const QList<int> &frames)
{
    m_ready = frames;
    update(0, 0, width(), rulerHeight());
}

void TimelineView::paintRuler(QPainter &p) const
{
    const ThemeColors &c = Theme::colors();
    const QRect gv = gridViewport();
    const QRect rr(gv.left(), 0, width() - gv.left(), rulerHeight());
    p.save();
    p.setClipRect(rr);
    p.fillRect(rr, c.window);
    const Scene &scene = m_doc->scene();
    const int fw = m_frameWidth;
    const int f0 = std::max(0, m_hbar->value() / fw);
    const int f1 = std::min(scene.frameCount - 1, (m_hbar->value() + gv.width()) / fw);
    QFont f = font();
    f.setPixelSize(kit::px(10));
    p.setFont(f);
    // Frame numbers below, seconds above them.
    const int second = std::max(1, int(std::lround(scene.fps)));
    int step = 1;
    for (int wanted : { 1, 2, 4, 6, 12, 24, 48, 120 }) {
        step = wanted;
        if (wanted * fw >= kit::px(m_seconds ? 38 : 30))
            break;
    }
    const int half = rulerHeight() / 2;
    for (int fr = f0 / step * step; fr <= f1 + 1; ++fr) {
        if (fr % second == 0 && fr > 0) {
            p.setPen(c.textDim);
            p.drawText(QRect(frameX(fr) + 4, 1, 60, half), Qt::AlignLeft | Qt::AlignVCenter,
                tr("%1 s").arg(fr / second));
        }
        if (fr > f1)
            break;
        // Counted from 1: 1, then every step.
        const bool label = fr == 0 || (fr + 1) % step == 0;
        if (!label)
            continue;
        p.setPen(fr == m_doc->currentFrame() ? c.text : c.textDim);
        const int x = frameX(fr);
        p.drawText(QRect(x - 30, half - 2, fw + 60, half), Qt::AlignCenter,
            m_seconds ? secondsPlusFrames(fr, scene.fps) : QString::number(fr + 1));
    }
    // Frames held ready to play.
    for (int fr : m_ready)
        if (fr >= f0 && fr <= f1)
            p.fillRect(QRect(frameX(fr), rulerHeight() - 2, fw, 2), c.accent);
    // Scene end
    const int endX = frameX(scene.frameCount);
    p.fillRect(QRect(endX - 1, half, 2, half), c.warning);
    p.fillRect(QRect(endX - 5, half, 10, 5), c.warning);
    // Playhead: the frame's number on the accent colour.
    const int cur = m_doc->currentFrame();
    const QString number
        = m_seconds ? secondsPlusFrames(cur, scene.fps) : QString::number(cur + 1);
    const int w = std::max(fw, p.fontMetrics().horizontalAdvance(number) + 8);
    const QRectF tag(frameX(cur) + (fw - w) / 2.0, half - 1, w, half - 1);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(Qt::NoPen);
    p.setBrush(c.accent);
    p.drawRoundedRect(tag, 4, 4);
    p.setPen(c.accentText);
    p.drawText(tag, Qt::AlignCenter, number);
    paintInstructions(p);
    paintMarks(p);
    p.restore();
}

// ---------------------------------------------------------------------------
// Operations

bool TimelineView::canDrop(Uid layer, Uid target, DropPos pos) const
{
    if (!m_doc)
        return false;
    Layer *l = m_doc->scene().findLayer(layer);
    Layer *t = m_doc->scene().findLayer(target);
    if (!l || !t || l == t || !l->parent || !t->parent || l->isAncestorOf(t))
        return false;
    if (pos == DropPos::Into && !t->isContainer())
        return false;
    return true;
}

bool TimelineView::moveLayerTo(Uid layer, Uid target, DropPos pos)
{
    if (!canDrop(layer, target, pos))
        return false;
    Layer *l = m_doc->scene().findLayer(layer);
    Layer *t = m_doc->scene().findLayer(target);
    Layer *newParent = nullptr;
    int idx = 0;
    if (pos == DropPos::Into
        || (pos == DropPos::Below && t->isContainer() && t->expanded && !t->children.empty())) {
        newParent = t;
        idx = 0;
    } else {
        newParent = t->parent;
        idx = t->indexInParent() + (pos == DropPos::Below ? 1 : 0);
    }
    if (newParent == l->parent) {
        const int cur = l->indexInParent();
        if (cur < idx)
            --idx;
        if (idx == cur)
            return false;
    }
    m_doc->moveLayer(layer, newParent->uid, idx);
    if (newParent != m_doc->rootLayer() && !newParent->expanded)
        m_doc->setLayerExpanded(newParent->uid, true);
    return true;
}

bool TimelineView::moveSelectedCells(int delta)
{
    return moveSelection(delta, 0, false);
}

bool TimelineView::moveSelection(int delta, int rows, bool copy)
{
    if (!m_doc)
        return false;
    const CellSelection sel = m_doc->cellSelection();
    if (sel.isEmpty())
        return false;
    delta = std::max(delta, -sel.from);
    delta = std::min(delta, m_doc->scene().frameCount - 1 - sel.to);
    // The topmost selected layer lands `rows` rows further.
    int first = -1;
    for (Uid uid : sel.layers)
        if (const int row = rowOfLayer(uid); row >= 0 && (first < 0 || row < first))
            first = row;
    const Layer *top = layerAtRow(first + rows);
    if (first < 0 || !top || (delta == 0 && rows == 0))
        return false;
    const int playhead = m_doc->currentFrame();
    const CellSelection moved = cels::move(*m_doc, sel, sel.from + delta,
        rows == 0 ? 0 : top->uid, copy);
    if (moved.isEmpty())
        return false;
    m_doc->setCellSelection(moved);
    m_doc->setCurrentLayer(moved.layers.first());
    m_doc->setCurrentFrame(clampFrame(playhead + delta));
    return true;
}

void TimelineView::copyCels()
{
    if (m_doc)
        cels::setClipboard(cels::copy(*m_doc, m_doc->effectiveCellSelection()));
}

void TimelineView::cutCels()
{
    if (m_doc)
        cels::cut(*m_doc, m_doc->effectiveCellSelection());
}

void TimelineView::pasteCels()
{
    if (m_doc)
        cels::pasteClipboard(*m_doc);
}

void TimelineView::duplicateCels()
{
    if (!m_doc)
        return;
    const CellSelection done = cels::duplicate(*m_doc, m_doc->effectiveCellSelection());
    if (!done.isEmpty()) {
        m_doc->setCellSelection(done);
        m_doc->setCurrentFrame(done.from);
    }
}

bool TimelineView::moveKeyframe(Uid layer, int from, int to)
{
    if (!m_doc)
        return false;
    Layer *l = m_doc->scene().findLayer(layer);
    to = clampFrame(to);
    if (!l || from == to || (!rig::hasKey(*l, from) && !space::hasKeyAt(*l, from)))
        return false;
    if (space::hasKeyAt(*l, from))
        space::moveKeys(*m_doc, layer, from, to);
    l = m_doc->scene().findLayer(layer);
    if (l && rig::hasKey(*l, from))
        rig::moveKeys(*m_doc, *l, from, to);
    return true;
}

void TimelineView::clearSelectedCells()
{
    if (!m_doc)
        return;
    forSelectedDrawingLayers(m_doc, tr("Clear Cells"),
        [this](Layer *l, int from, int to) { m_doc->clearCells(l->uid, from, to); });
}

void TimelineView::expandAll(bool expand)
{
    if (!m_doc)
        return;
    QVector<Uid> uids;
    m_doc->scene().forEachLayer([&](Layer *l) {
        if (l->isContainer() && l->parent)
            uids.push_back(l->uid);
    });
    m_doc->setLayersExpanded(uids, expand);
}

void TimelineView::selectCells(int rowA, int frameA, int rowB, int frameB)
{
    CellSelection sel;
    const int r0 = clampRow(std::min(rowA, rowB));
    const int r1 = clampRow(std::max(rowA, rowB));
    for (int r = r0; r <= r1; ++r)
        if (const Layer *l = layerAtRow(r))
            sel.layers << l->uid;
    sel.from = clampFrame(std::min(frameA, frameB));
    sel.to = clampFrame(std::max(frameA, frameB));
    m_doc->setCellSelection(sel);
}

// ---------------------------------------------------------------------------
// Inline editing

bool TimelineView::isEditing() const
{
    return m_editMode != EditMode::None;
}

void TimelineView::startEdit(EditMode mode, const QRect &rect, const QString &text)
{
    endEdit(false);
    m_editMode = mode;
    m_editor->setGeometry(rect);
    m_editor->setText(text);
    m_editor->show();
    m_editor->setFocus();
    m_editor->selectAll();
}

void TimelineView::commitEdit()
{
    endEdit(true);
}

void TimelineView::endEdit(bool commit)
{
    if (m_editMode == EditMode::None)
        return;
    const EditMode mode = m_editMode;
    m_editMode = EditMode::None; // Guards against re-entry from focus-out
    const QString text = m_editor->text().trimmed();
    const bool hadFocus = m_editor->hasFocus();
    m_editor->hide();
    if (hadFocus)
        setFocus();
    if (commit && m_doc && !text.isEmpty()) {
        if (mode == EditMode::LayerName) {
            Layer *l = m_doc->scene().findLayer(m_editLayer);
            if (l && l->name != text)
                m_doc->modifyLayer(m_editLayer, tr("Rename Layer"), [text](Layer &ly) { ly.name = text; });
        } else if (mode == EditMode::FlagName) {
            const int frame = m_editFlag;
            m_doc->modifyFlags(tr("Rename Flag"), [frame, text](QVector<FrameFlag> &all) {
                for (FrameFlag &f : all)
                    if (f.frame == frame)
                        f.name = text;
            });
        } else if (mode == EditMode::DrawingName) {
            m_doc->renameDrawing(m_editLayer, m_editDrawing, text);
        }
    }
    update();
}

void TimelineView::beginRenameLayer(Uid uid)
{
    const int row = rowOfLayer(uid);
    const Layer *l = layerAtRow(row);
    if (!l)
        return;
    const RowRects r = rowRects(row, l);
    m_editLayer = uid;
    startEdit(EditMode::LayerName, r.name.adjusted(-2, 2, 2, -2), l->name);
}

void TimelineView::beginRenameDrawing(int row, int frame)
{
    const Layer *l = layerAtRow(row);
    if (!l || !l->isDrawingLayer() || l->drawingNameAt(frame).isEmpty())
        return;
    const int s = l->exposureStart(frame);
    const QRect cr = cellRect(row, s);
    m_editLayer = l->uid;
    m_editDrawing = l->drawingNameAt(frame);
    startEdit(EditMode::DrawingName,
        QRect(cr.left(), cr.top() + 1, std::max(70, l->exposureLength(frame) * m_frameWidth),
            m_rowHeight - 2),
        m_editDrawing);
}

bool TimelineView::eventFilter(QObject *watched, QEvent *e)
{
    if (watched == m_editor && e->type() == QEvent::KeyPress
        && static_cast<QKeyEvent *>(e)->key() == Qt::Key_Escape) {
        endEdit(false);
        return true;
    }
    return QWidget::eventFilter(watched, e);
}

// ---------------------------------------------------------------------------
// Mouse

bool TimelineView::keyHit(int row, int frame, const QPoint &) const
{
    const Layer *l = layerAtRow(row);
    return l && (rig::hasKey(*l, frame) || space::hasKeyAt(*l, frame));
}

QRect TimelineView::fillHandleRect() const
{
    if (!m_doc)
        return {};
    const CellSelection &sel = m_doc->cellSelection();
    if (sel.isEmpty())
        return {};
    int lastRow = -1;
    for (Uid uid : sel.layers) {
        const Layer *l = m_doc->scene().findLayer(uid);
        if (!l || !l->isDrawingLayer())
            return {};
        lastRow = std::max(lastRow, rowOfLayer(uid));
    }
    if (lastRow < 0)
        return {};
    const QRect gv = gridViewport();
    const int x = frameX(sel.to + 1);
    const int y = gv.top() + (lastRow + 1) * m_rowHeight - m_vbar->value();
    const QRect r(x - 6, y - 6, 7, 7);
    return gv.contains(r.center()) ? r : QRect();
}

TimelineView::CelParts TimelineView::celParts(int row, const Layer *l, int from, int to) const
{
    CelParts parts;
    const int y = rulerHeight() + row * m_rowHeight - m_vbar->value();
    const int x0 = frameX(from), x1 = frameX(to + 1);
    parts.block = QRect(x0 + 1, y + 1, x1 - x0 - 2, m_rowHeight - 4);
    if (m_frameWidth < 10)
        return parts;
    QFont f = font();
    f.setPixelSize(kit::px(10));
    const QFontMetrics fm(f);
    int left = parts.block.left() + 3;
    if (m_pictures && m_rowHeight >= 32 && parts.block.width() >= 24)
        left = parts.block.left() + parts.block.height() * 4 / 3 + 4;
    const int numberWidth = fm.horizontalAdvance(l->drawingNameAt(from)) + 4;
    if (left + numberWidth > parts.block.right())
        return parts;
    parts.number = QRect(left - 2, parts.block.top(), numberWidth, parts.block.height());
    const int lengthWidth = fm.horizontalAdvance(QString::number(to - from + 1)) + 6;
    if (to > from && parts.number.right() + 4 + lengthWidth <= parts.block.right())
        parts.length = QRect(parts.block.right() - lengthWidth + 1, parts.block.top(), lengthWidth,
            parts.block.height());
    return parts;
}

QRect TimelineView::celNumberRect(int row, int frame) const
{
    const Layer *l = layerAtRow(row);
    if (!l || !l->isDrawingLayer() || l->drawingNameAt(frame).isEmpty())
        return {};
    const int s = l->exposureStart(frame);
    return celParts(row, l, s, s + l->exposureLength(frame) - 1).number;
}

QRect TimelineView::celLengthRect(int row, int frame) const
{
    const Layer *l = layerAtRow(row);
    if (!l || !l->isDrawingLayer() || l->drawingNameAt(frame).isEmpty())
        return {};
    const int s = l->exposureStart(frame);
    return celParts(row, l, s, s + l->exposureLength(frame) - 1).length;
}

// The edges of a cel are handles, and so are its number and its length when
// they are written (G187).
TimelineView::Handle TimelineView::handleAt(const QPoint &pos, Uid *layer, int *frame) const
{
    int row = 0, f = 0;
    if (!cellAt(pos, &row, &f))
        return Handle::None;
    const Layer *l = layerAtRow(row);
    if (!l || !l->isDrawingLayer() || l->isEffectivelyLocked() || l->drawingNameAt(f).isEmpty())
        return Handle::None;
    const int start = l->exposureStart(f);
    const int end = start + l->exposureLength(f) - 1;
    const CelParts parts = celParts(row, l, start, end);
    const int edge = std::clamp(m_frameWidth / 4, 3, 6);
    Handle handle = Handle::None;
    if (parts.length.contains(pos) || (f == end && frameX(end + 1) - pos.x() <= edge))
        handle = Handle::End;
    else if (parts.number.contains(pos) || (f == start && pos.x() - frameX(start) < edge))
        handle = Handle::Start;
    if (handle == Handle::None)
        return handle;
    if (layer)
        *layer = l->uid;
    if (frame)
        *frame = handle == Handle::End ? end : start;
    return handle;
}

void TimelineView::clickCell(int row, int frame)
{
    const Layer *l = layerAtRow(row);
    if (!l)
        return;
    m_doc->setCurrentLayer(l->uid);
    m_doc->setCurrentFrame(frame);
    m_anchorRow = row;
    m_anchorFrame = frame;
    selectCells(row, frame, row, frame);
}

void TimelineView::scrubSound(int frame)
{
    if (m_playback && m_playback->isPlaying())
        m_playback->stop();
    m_doc->setCurrentFrame(frame);
    if (m_playback && m_playback->sound()->scrubbing) {
        const Scene &scene = m_doc->scene();
        m_playback->sound()->start(scene, { scene.fps, 1, 0, scene.frameCount - 1, frame, false }, true);
    }
}

void TimelineView::mousePressEvent(QMouseEvent *e)
{
    if (!m_doc || e->button() != Qt::LeftButton) {
        if (e->button() == Qt::RightButton)
            return; // Handled by contextMenuEvent
        return QWidget::mousePressEvent(e);
    }
    endEdit(true);
    setFocus();
    const QPoint pos = e->position().toPoint();
    m_pressPos = pos;
    m_dragDelta = 0;

    if (!m_second && std::abs(pos.x() - m_treeWidth) <= 3 && pos.y() >= rulerHeight()) {
        m_drag = Drag::ResizeTree;
        return;
    }
    if (pos.y() < rulerHeight()) {
        if (pos.x() >= m_treeWidth - 3 && !rulerPress(pos)) {
            m_drag = Drag::Scrub;
            scrubSound(scrubFrame(pos.x()));
        }
        return;
    }
    if (pos.x() < m_treeWidth) {
        const int row = rowAtY(pos.y());
        Layer *l = layerAtRow(row);
        if (!l || pos.y() >= height() - kScrollBar)
            return;
        const RowRects r = rowRects(row, l);
        const Uid uid = l->uid;
        if (r.eye.contains(pos)) {
            m_doc->modifyLayer(uid, tr("Toggle Visibility"), [](Layer &ly) { ly.visible = !ly.visible; });
            return;
        }
        if (r.lock.contains(pos)) {
            m_doc->modifyLayer(uid, tr("Toggle Lock"), [](Layer &ly) { ly.locked = !ly.locked; });
            return;
        }
        if (l->isContainer() && r.arrow.contains(pos)) {
            m_doc->setLayerExpanded(uid, !l->expanded);
            return;
        }
        m_doc->setCurrentLayer(uid);
        m_dragLayer = uid;
        m_layerDragActive = false;
        m_drag = Drag::Layer;
        return;
    }

    int row = 0, frame = 0;
    if (!cellAt(pos, &row, &frame))
        return;
    Layer *l = layerAtRow(row);
    if (!l)
        return;
    m_pressFrame = frame;
    m_dragRows = 0;
    m_copyDrag = false;
    const CellSelection &sel = m_doc->cellSelection();
    const bool range = sel.to > sel.from || sel.layers.size() > 1;
    if (e->modifiers() == Qt::NoModifier || e->modifiers() == Qt::ControlModifier) {
        if (fillHandleRect().contains(pos)) {
            m_drag = Drag::FillHandle;
            m_fillTo = sel.to;
            return;
        }
        // Inside a selected range the whole range is grabbed, not one cel.
        const Handle handle = range && sel.contains(l->uid, frame)
            ? Handle::None
            : handleAt(pos, &m_rippleLayer, &m_rippleFrame);
        if (handle != Handle::None) {
            m_drag = handle == Handle::End ? Drag::RippleEdge : Drag::StartEdge;
            m_rippleEnd = m_newStart = m_rippleFrame;
            return;
        }
    }
    if ((e->modifiers() & Qt::AltModifier) && keyHit(row, frame, pos)) {
        m_drag = Drag::MoveKey;
        m_keyLayer = l->uid;
        m_keyFrom = frame;
        update();
        return;
    }
    if (e->modifiers() & Qt::ShiftModifier) {
        int ar = m_anchorRow >= 0 ? m_anchorRow : rowOfLayer(m_doc->currentLayerUid());
        int af = m_anchorFrame >= 0 ? m_anchorFrame : m_doc->currentFrame();
        if (ar < 0)
            ar = row;
        m_anchorRow = ar;
        m_anchorFrame = af;
        selectCells(ar, af, row, frame);
        m_doc->setCurrentFrame(frame);
        m_drag = Drag::Select;
        return;
    }
    if (sel.contains(l->uid, frame) && (range || (e->modifiers() & Qt::AltModifier))) {
        m_drag = Drag::MoveCells; // Becomes a plain click if it is not dragged
        return;
    }
    clickCell(row, frame);
    m_drag = Drag::Select;
}

void TimelineView::resolveDrop(const QPoint &pos)
{
    m_dropValid = false;
    int row = rowAtY(pos.y());
    if (row < 0)
        return;
    bool below = false;
    if (row >= rowCount()) {
        row = rowCount() - 1;
        below = true;
    }
    const Layer *t = layerAtRow(row);
    if (!t)
        return;
    const int local = pos.y() - (rulerHeight() + row * m_rowHeight - m_vbar->value());
    const double frac = below ? 1.0 : double(local) / m_rowHeight;
    DropPos dp;
    if (t->isContainer())
        dp = frac < 0.25 ? DropPos::Above : (frac > 0.75 ? DropPos::Below : DropPos::Into);
    else
        dp = frac < 0.5 ? DropPos::Above : DropPos::Below;
    m_dropTarget = t->uid;
    m_dropPos = dp;
    m_dropValid = canDrop(m_dragLayer, m_dropTarget, dp);
}

void TimelineView::mouseMoveEvent(QMouseEvent *e)
{
    if (!m_doc)
        return;
    const QPoint pos = e->position().toPoint();
    switch (m_drag) {
    case Drag::None:
        if (const int row = pos.x() < m_treeWidth ? rowAtY(pos.y()) : -1; row != m_hoverRow) {
            m_hoverRow = row;
            update(treeViewport());
        }
        if (!m_second && std::abs(pos.x() - m_treeWidth) <= 3 && pos.y() >= rulerHeight())
            setCursor(Qt::SplitHCursor);
        else if (fillHandleRect().contains(pos))
            setCursor(Qt::CrossCursor);
        else if (multiframe::isOn(*m_doc) && pos.y() < rulerHeight() && pos.y() >= rulerHeight() / 2 - 2
            && std::min(std::abs(pos.x() - multiHandleX(true)), std::abs(pos.x() - multiHandleX(false)))
                <= 6)
            setCursor(Qt::SizeHorCursor);
        else if (pos.y() < rulerHeight() && pos.y() >= rulerHeight() - 9 && pos.x() > m_treeWidth - 3
            && std::min(std::abs(pos.x() - rangeHandleX(true)), std::abs(pos.x() - rangeHandleX(false)))
                <= 5)
            setCursor(Qt::SizeHorCursor);
        else if (handleAt(pos, nullptr, nullptr) != Handle::None)
            setCursor(Qt::SizeHorCursor);
        else
            setCursor(Qt::ArrowCursor);
        break;
    case Drag::RippleEdge: {
        const Layer *l = m_doc->scene().findLayer(m_rippleLayer);
        const int start = l && m_rippleFrame < l->exposure.size() ? l->exposureStart(m_rippleFrame) : 0;
        const int end = std::max(start, clampFrame(frameAtX(pos.x())));
        if (end != m_rippleEnd) {
            m_rippleEnd = end;
            update();
        }
        break;
    }
    case Drag::StartEdge: {
        const Layer *l = m_doc->scene().findLayer(m_rippleLayer);
        if (!l || m_rippleFrame >= l->exposure.size() || (pos - m_pressPos).manhattanLength() < 3)
            break;
        const int end = m_rippleFrame + l->exposureLength(m_rippleFrame) - 1;
        // The cel before keeps at least one frame, so no drawing drops out.
        int low = 0;
        if (m_rippleFrame > 0) {
            const int before = l->exposureStart(m_rippleFrame - 1);
            low = l->exposure[m_rippleFrame - 1].isEmpty() ? before : before + 1;
        }
        const int delta = frameAtX(pos.x()) - m_pressFrame;
        const int start = std::clamp(m_rippleFrame + delta, low, end);
        if (start != m_newStart) {
            m_newStart = start;
            update();
        }
        break;
    }
    case Drag::FillHandle: {
        const int to = std::max(0, clampFrame(frameAtX(pos.x())));
        if (to != m_fillTo) {
            m_fillTo = to;
            update();
        }
        break;
    }
    case Drag::ResizeTree:
        m_treeWidth = std::clamp(pos.x(), 130, std::max(130, width() / 2));
        updateScrollRanges();
        if (m_editMode != EditMode::None)
            endEdit(false);
        update();
        break;
    case Drag::Flag:
    case Drag::RangeStart:
    case Drag::RangeEnd:
    case Drag::MultiStart:
    case Drag::MultiEnd:
        rulerDrag(pos);
        break;
    case Drag::Scrub: {
        const int frame = scrubFrame(pos.x());
        if (frame != m_doc->currentFrame())
            scrubSound(frame);
        break;
    }
    case Drag::Select: {
        const QRect gv = gridViewport();
        // Auto-scroll while dragging outside the grid
        if (pos.x() > gv.right())
            m_hbar->setValue(m_hbar->value() + m_frameWidth);
        else if (pos.x() < gv.left())
            m_hbar->setValue(m_hbar->value() - m_frameWidth);
        if (pos.y() > gv.bottom())
            m_vbar->setValue(m_vbar->value() + m_rowHeight / 2);
        else if (pos.y() < gv.top())
            m_vbar->setValue(m_vbar->value() - m_rowHeight / 2);
        const int row = clampRow(rowAtY(std::clamp(pos.y(), gv.top(), std::max(gv.top(), gv.bottom()))));
        const int frame = clampFrame(frameAtX(std::clamp(pos.x(), gv.left(), std::max(gv.left(), gv.right()))));
        if (m_anchorRow >= 0)
            selectCells(m_anchorRow, m_anchorFrame, row, frame);
        break;
    }
    case Drag::MoveCells:
    case Drag::MoveKey: {
        if ((pos - m_pressPos).manhattanLength() < 3 && m_dragDelta == 0 && m_dragRows == 0)
            break;
        int d = frameAtX(pos.x()) - m_pressFrame;
        if (m_drag == Drag::MoveCells) {
            const CellSelection &sel = m_doc->cellSelection();
            d = std::max(d, -sel.from);
            d = std::min(d, m_doc->scene().frameCount - 1 - sel.to);
        } else {
            d = clampFrame(m_keyFrom + d) - m_keyFrom;
        }
        int rows = 0;
        if (m_drag == Drag::MoveCells) {
            const CellSelection &sel = m_doc->cellSelection();
            m_copyDrag = e->modifiers() & Qt::AltModifier;
            setCursor(m_copyDrag ? Qt::DragCopyCursor : Qt::ClosedHandCursor);
            int first = rowCount(), last = -1;
            for (Uid uid : sel.layers) {
                first = std::min(first, rowOfLayer(uid));
                last = std::max(last, rowOfLayer(uid));
            }
            rows = std::clamp(rowAtY(pos.y()) - rowAtY(m_pressPos.y()), -first,
                std::max(-first, rowCount() - 1 - last));
        }
        if (d != m_dragDelta || rows != m_dragRows) {
            m_dragDelta = d;
            m_dragRows = rows;
            update();
        }
        break;
    }
    case Drag::Layer:
        if (!m_layerDragActive && (pos - m_pressPos).manhattanLength() > 5)
            m_layerDragActive = true;
        if (m_layerDragActive) {
            resolveDrop(pos);
            setCursor(m_dropValid ? Qt::DragMoveCursor : Qt::ForbiddenCursor);
            update();
        }
        break;
    }
}

void TimelineView::mouseReleaseEvent(QMouseEvent *e)
{
    if (!m_doc || e->button() != Qt::LeftButton)
        return;
    const Drag drag = m_drag;
    m_drag = Drag::None;
    unsetCursor();
    switch (drag) {
    case Drag::RangeStart:
    case Drag::RangeEnd:
        // A click on a handle without a drag still goes to that frame.
        if ((e->position().toPoint() - m_pressPos).manhattanLength() < 3)
            m_doc->setCurrentFrame(clampFrame(frameAtX(m_pressPos.x())));
        break;
    case Drag::RippleEdge:
    case Drag::StartEdge: {
        const Layer *l = m_doc->scene().findLayer(m_rippleLayer);
        const bool moved
            = drag == Drag::RippleEdge ? m_rippleEnd != m_rippleFrame : m_newStart != m_rippleFrame;
        if (!moved) {
            // A click on a handle is a click on its cel.
            int row = 0, frame = 0;
            if (cellAt(m_pressPos, &row, &frame))
                clickCell(row, frame);
        } else if (drag == Drag::RippleEdge) {
            m_doc->rippleCel(m_rippleLayer, m_rippleFrame, m_rippleEnd,
                bool(e->modifiers() & Qt::ControlModifier));
        } else if (l && m_rippleFrame < l->exposure.size()) {
            QVector<QString> exposure = l->exposure;
            const QString name = exposure[m_rippleFrame];
            const QString before = m_rippleFrame > 0 ? exposure[m_rippleFrame - 1] : QString();
            for (int f = m_newStart; f < m_rippleFrame; ++f)
                exposure[f] = name;
            for (int f = m_rippleFrame; f < m_newStart; ++f)
                exposure[f] = before;
            m_doc->setExposure(m_rippleLayer, exposure, tr("Move Cel Start"));
        }
        update();
        break;
    }
    case Drag::FillHandle: {
        const CellSelection sel = m_doc->cellSelection();
        if (!sel.isEmpty() && m_fillTo != sel.to) {
            QVector<Uid> todo;
            for (Uid uid : sel.layers)
                if (const Layer *l = m_doc->scene().findLayer(uid);
                    l && !l->isEffectivelyLocked()
                    && wp::fillCellPattern(l->exposure, sel.from, sel.to, m_fillTo) != l->exposure)
                    todo << uid;
            if (todo.size() > 1)
                m_doc->beginMacro(tr("Fill Cells"));
            for (Uid uid : todo)
                m_doc->fillCellPattern(uid, sel.from, sel.to, m_fillTo);
            if (todo.size() > 1)
                m_doc->endMacro();
            CellSelection ns = sel;
            ns.to = std::max(ns.from, m_fillTo);
            m_doc->setCellSelection(ns);
        }
        update();
        break;
    }
    case Drag::MoveCells: {
        const int d = m_dragDelta, rows = m_dragRows;
        const bool copy = e->modifiers() & Qt::AltModifier;
        m_dragDelta = m_dragRows = 0;
        if (d != 0 || rows != 0) {
            moveSelection(d, rows, copy);
        } else {
            // Plain click inside the selection: select just that cell
            int row = 0, frame = 0;
            if (cellAt(e->position().toPoint(), &row, &frame))
                clickCell(row, frame);
        }
        update();
        break;
    }
    case Drag::MoveKey: {
        const int d = m_dragDelta;
        m_dragDelta = 0;
        if (d != 0)
            moveKeyframe(m_keyLayer, m_keyFrom, m_keyFrom + d);
        update();
        break;
    }
    case Drag::Layer:
        if (m_layerDragActive && m_dropValid)
            moveLayerTo(m_dragLayer, m_dropTarget, m_dropPos);
        m_layerDragActive = false;
        m_dropValid = false;
        update();
        break;
    default:
        break;
    }
}

void TimelineView::mouseDoubleClickEvent(QMouseEvent *e)
{
    if (!m_doc || e->button() != Qt::LeftButton)
        return;
    const QPoint pos = e->position().toPoint();
    if (pos.y() < rulerHeight()) {
        m_drag = Drag::None;
        if (const int i = flagAt(pos); i >= 0)
            beginRenameFlag(m_doc->scene().marks.flags[i].frame);
        return;
    }
    if (pos.x() < m_treeWidth && pos.y() >= rulerHeight()) {
        const int row = rowAtY(pos.y());
        Layer *l = layerAtRow(row);
        if (l && rowRects(row, l).name.contains(pos))
            beginRenameLayer(l->uid);
        return;
    }
    int row = 0, frame = 0;
    if (!cellAt(pos, &row, &frame))
        return;
    Layer *l = layerAtRow(row);
    if (!l || !l->isDrawingLayer() || l->isEffectivelyLocked())
        return;
    if (l->drawingNameAt(frame).isEmpty()) {
        m_doc->createDrawing(l->uid, frame, false);
    } else {
        beginRenameDrawing(row, frame);
    }
}

void TimelineView::wheelEvent(QWheelEvent *e)
{
    const QPoint ad = e->angleDelta();
    if (e->modifiers() & Qt::ControlModifier) {
        const int dy = ad.y() != 0 ? ad.y() : ad.x();
        const QRect gv = gridViewport();
        const double px = std::clamp(e->position().x(), double(gv.left()), double(gv.right()));
        const double frameUnder = (px - gv.left() + m_hbar->value()) / double(m_frameWidth);
        setFrameWidth(m_frameWidth + (dy > 0 ? 2 : -2));
        m_hbar->setValue(int(frameUnder * m_frameWidth - (px - gv.left())));
    } else if ((e->modifiers() & Qt::ShiftModifier) || (ad.x() != 0 && ad.y() == 0
                   && !(e->modifiers() & Qt::AltModifier))) {
        const int d = ad.x() != 0 ? ad.x() : ad.y();
        m_hbar->setValue(m_hbar->value() - d / 120 * m_frameWidth * 3);
    } else if (e->modifiers() & Qt::AltModifier) {
        const int dy = ad.y() != 0 ? ad.y() : ad.x(); // Alt turns the wheel sideways
        setRowHeight(m_rowHeight + (dy > 0 ? 4 : -4));
    } else {
        m_vbar->setValue(m_vbar->value() - ad.y() * m_rowHeight / 120);
    }
    e->accept();
}

// ---------------------------------------------------------------------------
// Keyboard

bool TimelineView::event(QEvent *e)
{
    if (e->type() == QEvent::ToolTip && m_doc) {
        const auto *help = static_cast<QHelpEvent *>(e);
        int row, frame;
        if (cellAt(help->pos(), &row, &frame)) {
            const Layer *l = layerAtRow(row);
            QString text = celPreview(m_doc->scene(), l, frame);
            const int first = l->isDrawingLayer() ? l->exposureStart(frame) : frame;
            if (const QString note = l->cellNotes.value(first); !note.isEmpty())
                text += QStringLiteral("<p>%1</p>").arg(note.toHtmlEscaped());
            QToolTip::showText(help->globalPos(), text, this);
            return true;
        }
    }
    if (e->type() == QEvent::Leave && m_hoverRow >= 0) {
        m_hoverRow = -1;
        update();
    }
    if (e->type() == QEvent::ShortcutOverride) {
        const auto *ke = static_cast<QKeyEvent *>(e);
        const int k = ke->key();
        // Copy and paste mean cels while the timeline is being worked in.
        if (ke->matches(QKeySequence::Copy) || ke->matches(QKeySequence::Cut)
            || ke->matches(QKeySequence::Paste)
            || (ke->modifiers() == Qt::ControlModifier && k == Qt::Key_D)
            || (ke->modifiers() == Qt::ShiftModifier && k == Qt::Key_Delete)) {
            e->accept();
            return true;
        }
        if (isPlainKey(ke)
            && (k == Qt::Key_Delete || k == Qt::Key_Left || k == Qt::Key_Right || k == Qt::Key_Up
            || k == Qt::Key_Down || k == Qt::Key_F2)) {
            e->accept();
            return true;
        }
    }
    return QWidget::event(e);
}

void TimelineView::keyPressEvent(QKeyEvent *e)
{
    if (!m_doc)
        return QWidget::keyPressEvent(e);
    // Before Cut, which some platforms also put on Shift+Delete.
    if (e->modifiers() == Qt::ShiftModifier && e->key() == Qt::Key_Delete) {
        cels::remove(*m_doc, m_doc->effectiveCellSelection());
        return;
    }
    if (e->matches(QKeySequence::Copy))
        return copyCels();
    if (e->matches(QKeySequence::Cut))
        return cutCels();
    if (e->matches(QKeySequence::Paste))
        return pasteCels();
    if (e->modifiers() == Qt::ControlModifier && e->key() == Qt::Key_D)
        return duplicateCels();
    switch (e->key()) {
    case Qt::Key_Left:
        m_doc->setCurrentFrame(m_doc->currentFrame() - 1);
        break;
    case Qt::Key_Right:
        m_doc->setCurrentFrame(m_doc->currentFrame() + 1);
        break;
    case Qt::Key_Up:
    case Qt::Key_Down: {
        const int row = rowOfLayer(m_doc->currentLayerUid());
        const int next = clampRow((row < 0 ? 0 : row) + (e->key() == Qt::Key_Up ? -1 : 1));
        if (const Layer *l = layerAtRow(next))
            m_doc->setCurrentLayer(l->uid);
        break;
    }
    case Qt::Key_Delete:
        clearSelectedCells();
        break;
    case Qt::Key_F2:
        if (m_doc->currentLayer())
            beginRenameLayer(m_doc->currentLayerUid());
        break;
    default:
        QWidget::keyPressEvent(e);
        return;
    }
    e->accept();
}

// ---------------------------------------------------------------------------
// Context menus

void TimelineView::contextMenuEvent(QContextMenuEvent *e)
{
    if (!m_doc)
        return;
    endEdit(true);
    const QPoint pos = e->pos();
    if (pos.y() < rulerHeight()) {
        if (pos.x() >= m_treeWidth)
            showRulerMenu(e->globalPos(), pos);
        return;
    }
    if (pos.x() < m_treeWidth) {
        showTreeMenu(e->globalPos(), rowAtY(pos.y()));
        return;
    }
    int row = 0, frame = 0;
    if (cellAt(pos, &row, &frame))
        showCellMenu(e->globalPos(), row, frame);
}

void TimelineView::showTreeMenu(const QPoint &globalPos, int row)
{
    Layer *l = layerAtRow(row);
    QMenu menu(this);
    Document *doc = m_doc;
    if (l)
        doc->setCurrentLayer(l->uid);
    const Uid uid = l ? l->uid : 0;
    menu.addAction(icon(QStringLiteral("actions/layer-drawing")), tr("New Drawing Layer"),
        [doc]() { doc->addLayer(LayerType::Drawing); });
    menu.addAction(icon(QStringLiteral("actions/layer-peg")), tr("New Peg"),
        [doc]() { doc->addLayer(LayerType::Peg); });
    menu.addAction(icon(QStringLiteral("actions/layer-group")), tr("New Group"),
        [doc]() { doc->addLayer(LayerType::Group); });
    if (l) {
        menu.addSeparator();
        menu.addAction(tr("Rename"), [this, uid]() { beginRenameLayer(uid); });
        menu.addAction(tr("Duplicate"), [doc, uid]() { doc->duplicateLayer(uid); });
        menu.addAction(icon(QStringLiteral("actions/delete")), tr("Delete"),
            [doc, uid]() { doc->removeLayer(uid); });
        QMenu *tags = menu.addMenu(tr("Colour Tag"));
        tags->addAction(tr("None"), [doc, uid]() {
            doc->modifyLayer(uid, tr("Colour Tag"), [](Layer &ly) { ly.tagColor = QColor(); });
        });
        static const char *names[] = { QT_TR_NOOP("Red"), QT_TR_NOOP("Orange"), QT_TR_NOOP("Yellow"),
            QT_TR_NOOP("Green"), QT_TR_NOOP("Teal"), QT_TR_NOOP("Blue"), QT_TR_NOOP("Purple"),
            QT_TR_NOOP("Pink") };
        for (int i = 0; i < 8; ++i) {
            QPixmap pm(12, 12);
            pm.fill(kTagColors[i]);
            const QColor col = kTagColors[i];
            tags->addAction(QIcon(pm), tr(names[i]), [doc, uid, col]() {
                doc->modifyLayer(uid, tr("Colour Tag"), [col](Layer &ly) { ly.tagColor = col; });
            });
        }
    }
    menu.addSeparator();
    menu.addAction(icon(QStringLiteral("actions/expand")), tr("Expand All"),
        [this]() { expandAll(true); });
    menu.addAction(icon(QStringLiteral("actions/collapse")), tr("Collapse All"),
        [this]() { expandAll(false); });
    menu.exec(globalPos);
}

void TimelineView::showCard(QWidget *content, const QRect &anchorInWindow)
{
    if (m_card) {
        m_card->dismiss();
        m_card->deleteLater();
    }
    m_card = new kit::Card(window());
    m_card->setContent(content);
    m_card->openAt(anchorInWindow, Qt::TopEdge);
}

kit::Card *TimelineView::newCard(QWidget *content, int frame, int row)
{
    const QRect cell = cellRect(row, frame);
    showCard(content, QRect(mapTo(window(), cell.topLeft()), cell.size()));
    return m_card;
}

void TimelineView::openTiming()
{
    if (!m_doc)
        return;
    const CellSelection cells = m_doc->effectiveCellSelection();
    if (cells.isEmpty())
        return;
    const Layer *l = m_doc->layer(cells.layers.first());
    if (!l || !l->isDrawingLayer() || l->isEffectivelyLocked())
        return;
    struct Preview {
        CellSelection cells;
        cels::Timing op = cels::Timing::Set;
        int value = 1;
        quint64 applied = 0; // The document's edit count right after the preview
    };
    auto state = std::make_shared<Preview>();
    state->cells = cells;
    state->value = std::max(1, l->exposureLength(cells.from));
    Document *doc = m_doc;
    auto revert = [doc, state]() {
        if (state->applied && doc->editSerial() == state->applied) {
            doc->undoStack()->undo();
            doc->setCellSelection(state->cells);
        }
        state->applied = 0;
    };
    auto apply = [doc, state, revert]() {
        revert();
        const int before = doc->undoStack()->index();
        const CellSelection done = cels::retime(*doc, state->cells, state->op, state->value);
        if (done.isEmpty())
            return;
        doc->setCellSelection(done);
        if (doc->undoStack()->index() > before)
            state->applied = doc->editSerial();
    };
    auto *form = new OptionsForm;
    form->setMinimumWidth(kit::px(260));
    auto *value = new SliderSpin(1, std::max(48, state->value), state->value, 0);
    form->addButtonRow(tr("Exposure"),
        { tr("Frames"), QStringLiteral("\u00d7"), QStringLiteral("\u00f7"), QStringLiteral("+"),
            QStringLiteral("\u2212") },
        0, [state, apply, value](int i) {
            state->op = cels::Timing(i);
            // Each kind of change starts where it does something small.
            const int start = i == 0 ? state->value : i <= 2 ? 2 : 1;
            {
                const QSignalBlocker block(value);
                value->setValue(start);
            }
            state->value = start;
            apply();
        });
    connect(value, &SliderSpin::valueChanged, value, [state, apply](double v) {
        state->value = int(v);
        apply();
    });
    form->addFullWidthWidget(value);
    auto *back = new QPushButton(tr("Put Back"));
    back->setObjectName(QStringLiteral("timingPutBack"));
    form->addFullWidthWidget(back);
    kit::Card *card = newCard(form, cells.from, rowOfLayer(cells.layers.first()));
    connect(back, &QPushButton::clicked, card, [revert, card]() {
        revert();
        card->dismiss();
    });
}

QVector<int> TimelineView::plannedFrames(const Layer *layer, int from, int to)
{
    QVector<int> frames;
    const QString name = layer->drawingNameAt(from);
    for (const InbetweenChart &chart : layer->charts) {
        if (chart.fromDrawing != name)
            continue;
        const int length = to - from + 1;
        for (double t : chart.ticks) {
            const int f = from + int(std::lround(t * length));
            if (f > from && f <= to && !frames.contains(f))
                frames << f;
        }
        break;
    }
    return frames;
}

void TimelineView::openPlan()
{
    if (!m_doc)
        return;
    const CellSelection cells = m_doc->effectiveCellSelection();
    if (cells.isEmpty())
        return;
    const Uid uid = cells.layers.first();
    const Layer *l = m_doc->layer(uid);
    if (!l || !l->isDrawingLayer() || l->isEffectivelyLocked()
        || l->drawingNameAt(cells.from).isEmpty())
        return;
    const int first = l->exposureStart(cells.from);
    const int length = l->exposureLength(cells.from);
    const QString name = l->drawingNameAt(first);
    int count = 0;
    for (const InbetweenChart &chart : l->charts)
        if (chart.fromDrawing == name)
            count = int(chart.ticks.size());

    struct Plan {
        int count = 0;
        ChartSpacing spacing = ChartSpacing::Even;
    };
    auto state = std::make_shared<Plan>(Plan { count, ChartSpacing::Even });
    Document *doc = m_doc;
    const int serial = ++m_plans; // One undo step for one card
    auto apply = [doc, uid, name, first, length, state, serial]() {
        const Layer *l = doc->layer(uid);
        if (!l)
            return;
        // The next drawing, where the movement arrives.
        InbetweenChart chart;
        chart.fromDrawing = name;
        for (int f = first + length; f < l->exposure.size(); ++f)
            if (!l->exposure[f].isEmpty() && l->exposure[f] != name) {
                chart.toDrawing = l->exposure[f];
                break;
            }
        chart.ticks = chartTicks(state->count, state->spacing);
        doc->modifyLayer(uid, tr("Plan In-betweens"), [&chart](Layer &ly) {
            ly.charts.removeIf(
                [&chart](const InbetweenChart &c) { return c.fromDrawing == chart.fromDrawing; });
            if (!chart.ticks.isEmpty())
                ly.charts.push_back(chart);
        }, QStringLiteral("plan%1").arg(serial));
    };
    auto *form = new OptionsForm;
    form->setMinimumWidth(kit::px(260));
    auto every = std::make_shared<QPointer<SliderSpin>>();
    auto *number = form->addSlider(
        tr("In-betweens"), 0, 12, count, 0, [state, apply, every, length](double v) {
            state->count = int(v);
            if (*every)
                (*every)->setValue(std::max(1, length / (state->count + 1)));
            apply();
        });
    // The same plan said the other way round: one drawing every so many frames.
    *every = form->addSlider(tr("Or frames apart"), 1, 24, std::max(1, length / (count + 1)), 0,
        [state, apply, number, length](double v) {
            state->count = std::clamp((length - 1) / int(v), 0, 12);
            number->setValue(state->count);
            apply();
        });
    form->addButtonRow(tr("Spacing"), { tr("Even"), tr("Slow Out"), tr("Slow In") }, 0,
        [state, apply](int i) {
            state->spacing = ChartSpacing(i);
            apply();
        });
    newCard(form, first, rowOfLayer(uid));
}

void TimelineView::openNote()
{
    if (!m_doc)
        return;
    const CellSelection cells = m_doc->effectiveCellSelection();
    if (cells.isEmpty())
        return;
    const Uid uid = cells.layers.first();
    const Layer *l = m_doc->layer(uid);
    if (!l || !l->isDrawingLayer() || l->isEffectivelyLocked()
        || l->drawingNameAt(cells.from).isEmpty())
        return;
    const int first = l->exposureStart(cells.from);
    auto *edit = new QLineEdit(l->cellNotes.value(first));
    edit->setPlaceholderText(tr("Note for this cel"));
    edit->setMinimumWidth(kit::px(230));
    kit::Card *card = newCard(edit, first, rowOfLayer(uid));
    connect(edit, &QLineEdit::returnPressed, card, &kit::Card::dismiss);
    Document *doc = m_doc;
    const int serial = ++m_plans; // One undo step for one card
    // Kept while it is typed, so that saving or closing never loses it.
    connect(edit, &QLineEdit::textEdited, doc, [doc, uid, first, serial](const QString &typed) {
        const Layer *l = doc->layer(uid);
        const QString text = typed.trimmed();
        if (!l || l->cellNotes.value(first) == text)
            return;
        doc->modifyLayer(uid, tr("Cel Note"), [first, text](Layer &ly) {
            if (text.isEmpty())
                ly.cellNotes.remove(first);
            else
                ly.cellNotes.insert(first, text);
        }, QStringLiteral("note%1").arg(serial));
    });
    edit->setFocus();
}

void TimelineView::showCellMenu(const QPoint &globalPos, int row, int frame)
{
    Layer *l = layerAtRow(row);
    if (!l)
        return;
    Document *doc = m_doc;
    if (!doc->cellSelection().contains(l->uid, frame)) {
        doc->setCurrentLayer(l->uid);
        doc->setCurrentFrame(frame);
        m_anchorRow = row;
        m_anchorFrame = frame;
        selectCells(row, frame, row, frame);
    }
    const bool open = !l->isEffectivelyLocked();
    const bool drawn = l->isDrawingLayer() && !l->drawingNameAt(frame).isEmpty();
    QMenu menu(this);
    menu.addAction(icon(QStringLiteral("actions/cut")), tr("Cut"), this, [this]() { cutCels(); })
        ->setEnabled(open);
    menu.addAction(icon(QStringLiteral("actions/copy")), tr("Copy"), this, [this]() { copyCels(); });
    menu.addAction(icon(QStringLiteral("actions/paste")), tr("Paste"), this, [this]() { pasteCels(); })
        ->setEnabled(open && !cels::clipboard().isEmpty());
    menu.addAction(icon(QStringLiteral("actions/duplicate")), tr("Duplicate Cels"), this,
        [this]() { duplicateCels(); })
        ->setEnabled(open);
    menu.addAction(icon(QStringLiteral("actions/delete")), tr("Delete Cels"), this,
        [doc]() { cels::remove(*doc, doc->effectiveCellSelection()); })
        ->setEnabled(open);
    menu.addSeparator();
    // Prefer the global (shortcut-bearing) actions; fall back to direct Document calls.
    auto cmd = [&](QMenu *m, const char *id, const QString &text, std::function<void()> fn) {
        if (QAction *a = ActionManager::instance()->action(QString::fromLatin1(id)))
            m->addAction(a);
        else
            m->addAction(text, this, std::move(fn));
    };
    cmd(&menu, "timeline.newDrawing", tr("New Drawing"), [doc]() {
        const CellSelection sel = doc->effectiveCellSelection();
        doc->beginMacro(tr("New Drawing"));
        for (Uid uid : sel.layers) {
            Layer *ly = doc->scene().findLayer(uid);
            if (ly && ly->isDrawingLayer() && !ly->isEffectivelyLocked())
                doc->createDrawing(uid, sel.from, false);
        }
        doc->endMacro();
    });
    cmd(&menu, "timeline.duplicateDrawing", tr("Duplicate Drawing"), [doc]() {
        const CellSelection sel = doc->effectiveCellSelection();
        doc->beginMacro(tr("Duplicate Drawing"));
        for (Uid uid : sel.layers) {
            Layer *ly = doc->scene().findLayer(uid);
            if (ly && ly->isDrawingLayer() && !ly->isEffectivelyLocked()
                && !ly->drawingNameAt(sel.from).isEmpty())
                doc->createDrawing(uid, sel.from, true);
        }
        doc->endMacro();
    });
    menu.addSeparator();
    cmd(&menu, "timeline.extendExposure", tr("Extend Exposure"), [doc]() {
        forSelectedDrawingLayers(doc, tr("Extend Exposure"),
            [doc](Layer *ly, int, int to) { doc->extendExposure(ly->uid, to); });
    });
    cmd(&menu, "timeline.clearCells", tr("Clear Cells"), [this]() { clearSelectedCells(); });
    cmd(&menu, "timeline.insertCell", tr("Insert Blank Cells"), [doc]() {
        forSelectedDrawingLayers(doc, tr("Insert Blank Cells"), [doc](Layer *ly, int from, int to) {
            doc->insertBlankCells(ly->uid, from, to - from + 1);
        });
    });
    QMenu *steps = menu.addMenu(tr("Set Exposure"));
    static const char *stepIds[] = { "timeline.on1s", "timeline.on2s", "timeline.on3s", "timeline.on4s" };
    for (int s = 1; s <= 4; ++s)
        cmd(steps, stepIds[s - 1], tr("Set Exposure on %1s").arg(s), [doc, s]() {
            forSelectedDrawingLayers(doc, tr("Set Exposure"), [doc, s](Layer *ly, int from, int to) {
                doc->setExposureStep(
                    ly->uid, from, to == from ? doc->scene().frameCount - 1 : to, s);
            });
        });
    cmd(&menu, "timeline.cycle", tr("Create Cycle"), [doc]() {
        forSelectedDrawingLayers(doc, tr("Create Cycle"), [doc](Layer *ly, int from, int to) {
            doc->createCycle(ly->uid, from, to, 2, false);
        });
    });
    menu.addAction(tr("Exposure and Timing..."), this, [this]() { openTiming(); })
        ->setEnabled(open);
    cmd(&menu, "timeline.splitHold", tr("Split Hold at Playhead"),
        [doc]() { timing::splitHolds(*doc, false); });
    menu.addAction(tr("Blank After"), this,
        [doc]() { cels::blankAfter(*doc, doc->effectiveCellSelection()); })
        ->setEnabled(open);
    QMenu *repeats = menu.addMenu(tr("Repeat After"));
    repeats->setEnabled(open);
    static const std::pair<const char *, cels::Repeat> repeatItems[] = {
        { QT_TR_NOOP("Nothing"), cels::Repeat::None }, { QT_TR_NOOP("Loop"), cels::Repeat::Loop },
        { QT_TR_NOOP("Ping-Pong"), cels::Repeat::PingPong },
        { QT_TR_NOOP("Hold the Last Drawing"), cels::Repeat::Hold } };
    for (const auto &item : repeatItems)
        repeats->addAction(tr(item.first), this, [doc, mode = item.second]() {
            cels::repeat(*doc, doc->effectiveCellSelection(), mode);
        });
    menu.addAction(tr("Plan In-betweens..."), this, [this]() { openPlan(); })
        ->setEnabled(open && drawn);
    menu.addAction(tr("Note..."), this, [this]() { openNote(); })->setEnabled(open && drawn);
    menu.addSeparator();
    QMenu *marks = menu.addMenu(tr("Mark Drawing"));
    struct MarkItem {
        const char *text;
        DrawingMark mark;
    };
    static const MarkItem markItems[] = { { QT_TR_NOOP("Key (K)"), DrawingMark::Key },
        { QT_TR_NOOP("Breakdown (B)"), DrawingMark::Breakdown },
        { QT_TR_NOOP("In-Between (I)"), DrawingMark::InBetween },
        { QT_TR_NOOP("None"), DrawingMark::None } };
    for (const MarkItem &mi : markItems) {
        const DrawingMark mark = mi.mark;
        marks->addAction(tr(mi.text), [doc, mark]() {
            const CellSelection sel = doc->effectiveCellSelection();
            doc->beginMacro(tr("Mark Drawing"));
            for (Uid uid : sel.layers) {
                Layer *ly = doc->scene().findLayer(uid);
                if (!ly || !ly->isDrawingLayer())
                    continue;
                std::set<QString> names;
                for (int f = sel.from; f <= sel.to; ++f) {
                    const QString n = ly->drawingNameAt(f);
                    if (!n.isEmpty())
                        names.insert(n);
                }
                for (const QString &n : names)
                    doc->setDrawingMark(uid, n, mark);
            }
            doc->endMacro();
        });
    }
    marks->addSeparator();
    for (bool retake : { true, false }) {
        marks->addAction(retake ? tr("Retake") : tr("Clear Retake"), [doc, retake]() {
            const CellSelection sel = doc->effectiveCellSelection();
            QVector<std::pair<Uid, QString>> todo;
            for (Uid uid : sel.layers) {
                Layer *ly = doc->scene().findLayer(uid);
                if (!ly || !ly->isDrawingLayer())
                    continue;
                for (int f = sel.from; f <= sel.to; ++f) {
                    const QString n = ly->drawingNameAt(f);
                    const Drawing *d = n.isEmpty() ? nullptr : ly->findDrawing(n);
                    if (d && d->retake != retake && !todo.contains({ uid, n }))
                        todo.push_back({ uid, n });
                }
            }
            if (todo.isEmpty())
                return;
            doc->beginMacro(retake ? tr("Mark Retake") : tr("Clear Retake"));
            for (const auto &it : todo)
                doc->setDrawingRetake(it.first, it.second, retake);
            doc->endMacro();
        });
    }
    QMenu *cellOps = menu.addMenu(tr("Cell Operations"));
    struct OpItem {
        const char *text;
        CellOp op;
        int n;
    };
    static const OpItem opItems[] = { { QT_TR_NOOP("Reverse"), CellOp::Reverse, 2 },
        { QT_TR_NOOP("Random"), CellOp::Random, 2 },
        { QT_TR_NOOP("Autoexpose"), CellOp::Autoexpose, 2 },
        { QT_TR_NOOP("Roll Up"), CellOp::RollUp, 2 },
        { QT_TR_NOOP("Roll Down"), CellOp::RollDown, 2 },
        { QT_TR_NOOP("Each 2"), CellOp::Each, 2 }, { QT_TR_NOOP("Each 3"), CellOp::Each, 3 },
        { QT_TR_NOOP("Each 4"), CellOp::Each, 4 },
        { QT_TR_NOOP("Reset Step"), CellOp::ResetStep, 2 } };
    for (const OpItem &oi : opItems) {
        const OpItem item = oi;
        cellOps->addAction(tr(item.text), [doc, item]() {
            const CellSelection sel = doc->effectiveCellSelection();
            CellOpParams params;
            params.n = item.n;
            params.seed = quint32(QDateTime::currentSecsSinceEpoch());
            doc->applyCellOp(sel.layers, sel.from, sel.to, item.op, params);
        });
    }
    menu.addSeparator();
    auto forKeyLayers = [doc](const QString &text, const std::function<void(Uid, int)> &fn) {
        const CellSelection sel = doc->effectiveCellSelection();
        doc->beginMacro(text);
        for (Uid uid : sel.layers)
            for (int f = sel.from; f <= sel.to; ++f)
                fn(uid, f);
        doc->endMacro();
    };
    QMenu *keys = menu.addMenu(icon(QStringLiteral("actions/keyframe")), tr("Keyframes"));
    keys->addAction(icon(QStringLiteral("actions/keyframe")), tr("Insert Keyframe"),
        [doc, forKeyLayers]() {
            forKeyLayers(tr("Insert Keyframe"), [doc](Uid u, int f) { doc->insertKeyframe(u, f); });
        });
    keys->addAction(icon(QStringLiteral("actions/keyframe-remove")), tr("Delete Keyframe"),
        [doc, forKeyLayers]() {
            forKeyLayers(tr("Delete Keyframe"), [doc](Uid u, int f) { doc->removeKeyframes(u, f); });
        });
    QMenu *interp = keys->addMenu(tr("Interpolation"));
    struct InterpItem {
        const char *text;
        Interpolation i;
    };
    static const InterpItem interpItems[] = { { QT_TR_NOOP("Smooth"), Interpolation::Smooth },
        { QT_TR_NOOP("Linear"), Interpolation::Linear },
        { QT_TR_NOOP("Stop-Motion"), Interpolation::Constant } };
    for (const InterpItem &ii : interpItems) {
        const Interpolation i = ii.i;
        interp->addAction(tr(ii.text), [doc, forKeyLayers, i]() {
            forKeyLayers(tr("Set Interpolation"), [doc, i](Uid u, int f) {
                const Layer *ly = doc->scene().findLayer(u);
                if (ly && rig::hasKey(*ly, f))
                    doc->setKeyInterpolation(u, f, i);
            });
        });
    }
    menu.exec(globalPos);
}

} // namespace wp
