#include "widgets/KeyUtil.h"
#include "panels/timeline/TimelinePanel.h"

#include "app/ActionManager.h"
#include "panels/CelPreview.h"
#include <QHelpEvent>
#include <QToolTip>
#include "app/PlaybackController.h"
#include "app/Theme.h"

#include <QContextMenuEvent>
#include <QDateTime>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPolygonF>
#include <QResizeEvent>
#include <QScrollBar>
#include <QWheelEvent>

#include <algorithm>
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
    setMinimumHeight(kRulerHeight + kRowHeight * 2 + kScrollBar);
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
        cancelInteraction();
        rebuild();
    });
    connect(m_doc, &Document::layersChanged, this, &TimelineView::rebuild);
    connect(m_doc, &Document::viewOptionsChanged, this, [this]() {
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
        ensureFrameVisible(f);
        update();
    });
    connect(m_doc, &Document::currentLayerChanged, this, [this](Uid) { update(); });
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
    return QRect(m_treeWidth, kRulerHeight, std::max(0, width() - m_treeWidth - kScrollBar),
        std::max(0, height() - kRulerHeight - kScrollBar));
}

QRect TimelineView::treeViewport() const
{
    return QRect(0, kRulerHeight, m_treeWidth, std::max(0, height() - kRulerHeight - kScrollBar));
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
    const int v = y - kRulerHeight + m_vbar->value();
    return v < 0 ? -1 : v / kRowHeight;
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
    return QRect(frameX(frame), kRulerHeight + row * kRowHeight - m_vbar->value(), m_frameWidth,
        kRowHeight);
}

QPoint TimelineView::treeRowCenter(int row) const
{
    return QPoint(m_treeWidth / 2, kRulerHeight + row * kRowHeight - m_vbar->value() + kRowHeight / 2);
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

void TimelineView::updateScrollRanges()
{
    layoutScrollBars();
    const QRect gv = gridViewport();
    const int frames = m_doc ? m_doc->scene().frameCount : 0;
    m_vbar->setRange(0, std::max(0, rowCount() * kRowHeight - gv.height()));
    m_vbar->setPageStep(std::max(1, gv.height()));
    m_vbar->setSingleStep(kRowHeight);
    m_hbar->setRange(0, std::max(0, (frames + 8) * m_frameWidth - gv.width()));
    m_hbar->setPageStep(std::max(1, gv.width()));
    m_hbar->setSingleStep(m_frameWidth * 2);
}

void TimelineView::layoutScrollBars()
{
    m_vbar->setGeometry(width() - kScrollBar, kRulerHeight, kScrollBar,
        std::max(0, height() - kRulerHeight - kScrollBar));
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

void TimelineView::updateRow(Uid uid)
{
    const int row = rowOfLayer(uid);
    if (row < 0)
        return update();
    update(QRect(0, kRulerHeight + row * kRowHeight - m_vbar->value(), width(), kRowHeight));
}

TimelineView::RowRects TimelineView::rowRects(int row, const Layer *l) const
{
    RowRects r;
    const int y = kRulerHeight + row * kRowHeight - m_vbar->value();
    const int x = 8 + l->depth() * 14;
    r.tag = QRect(0, y + 2, 3, kRowHeight - 4);
    r.arrow = QRect(x, y, 14, kRowHeight);
    r.icon = QRect(x + 15, y + 4, 16, 16);
    r.lock = QRect(m_treeWidth - 22, y + 4, 16, 16);
    r.eye = QRect(m_treeWidth - 42, y + 4, 16, 16);
    r.badge = l->isDrawingLayer() ? QRect(m_treeWidth - 58, y + 6, 12, 12) : QRect();
    const int nameRight = (r.badge.isNull() ? r.eye.left() : r.badge.left()) - 4;
    r.name = QRect(x + 34, y, std::max(10, nameRight - (x + 34)), kRowHeight);
    return r;
}

// ---------------------------------------------------------------------------
// Painting

void TimelineView::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    const ThemeColors &c = Theme::colors();
    p.fillRect(rect(), c.panel);
    if (!m_doc)
        return;
    p.setFont(font());
    paintGrid(p);
    paintTree(p);
    paintRuler(p);
    // Corner above the tree
    p.fillRect(QRect(0, 0, m_treeWidth, kRulerHeight), c.panelAlt);
    p.setPen(c.border);
    p.drawLine(0, kRulerHeight - 1, m_treeWidth, kRulerHeight - 1);
    p.drawLine(m_treeWidth - 1, 0, m_treeWidth - 1, height());
    p.setPen(c.textDim);
    p.drawText(QRect(10, 0, m_treeWidth - 20, kRulerHeight), Qt::AlignVCenter | Qt::AlignLeft,
        tr("Layers"));
    // Scrollbar corner
    p.fillRect(QRect(0, height() - kScrollBar, m_treeWidth, kScrollBar), c.panel);
    p.fillRect(QRect(width() - kScrollBar, height() - kScrollBar, kScrollBar, kScrollBar), c.panel);
}

void TimelineView::paintTree(QPainter &p) const
{
    const ThemeColors &c = Theme::colors();
    const QRect tv = treeViewport();
    p.save();
    p.setClipRect(tv);
    p.fillRect(tv, c.panel);
    const int first = std::max(0, m_vbar->value() / kRowHeight);
    const int last = std::min(rowCount() - 1, (m_vbar->value() + tv.height()) / kRowHeight);
    QFont small = font();
    for (int row = first; row <= last; ++row) {
        const Layer *l = m_rows[row];
        const int y = tv.top() + row * kRowHeight - m_vbar->value();
        const QRect rr(0, y, m_treeWidth - 1, kRowHeight);
        const bool current = l->uid == m_doc->currentLayerUid();
        p.fillRect(rr, current ? withAlpha(c.accent, 60) : (row % 2 ? c.panelAlt : c.panel));
        p.setPen(withAlpha(c.border, 120));
        p.drawLine(rr.bottomLeft(), rr.bottomRight());
        const RowRects r = rowRects(row, l);
        if (l->tagColor.isValid())
            p.fillRect(r.tag, l->tagColor);
        const bool hidden = !l->visible;
        p.setOpacity(hidden ? 0.5 : 1.0);

        if (l->isContainer()) {
            p.setPen(Qt::NoPen);
            p.setBrush(c.textDim);
            const QPointF m = r.arrow.center();
            if (l->expanded)
                p.drawPolygon(QPolygonF({ m + QPointF(-4, -2), m + QPointF(4, -2), m + QPointF(0, 3) }));
            else
                p.drawPolygon(QPolygonF({ m + QPointF(-2, -4), m + QPointF(3, 0), m + QPointF(-2, 4) }));
        }
        const QString iconName = l->type == LayerType::Drawing ? QStringLiteral("actions/layer-drawing")
            : l->type == LayerType::Peg                        ? QStringLiteral("actions/layer-peg")
                                                               : QStringLiteral("actions/layer-group");
        if (!drawIcon(p, iconName, r.icon)) {
            p.setPen(c.textDim);
            p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(r.icon.adjusted(2, 2, -2, -2), 2, 2);
        }
        p.setPen(c.text);
        const QString name = p.fontMetrics().elidedText(l->name, Qt::ElideRight, r.name.width());
        if (!(m_editMode == EditMode::LayerName && m_editLayer == l->uid))
            p.drawText(r.name, Qt::AlignVCenter | Qt::AlignLeft, name);
        if (l->isDrawingLayer()) {
            const bool bmp = l->artMode[int(m_doc->currentArtLayer())] == ArtMode::Bitmap;
            p.setPen(c.textDim);
            p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(r.badge, 2, 2);
            QFont f = font();
            f.setPixelSize(9);
            p.setFont(f);
            p.drawText(r.badge, Qt::AlignCenter, bmp ? QStringLiteral("B") : QStringLiteral("V"));
            p.setFont(small);
        }
        p.setOpacity(1.0);
        // Eye and lock toggles
        if (!drawIcon(p, l->visible ? QStringLiteral("actions/eye") : QStringLiteral("actions/eye-off"), r.eye)) {
            p.setPen(l->visible ? c.text : c.textDim);
            p.setBrush(l->visible ? withAlpha(c.text, 90) : Qt::NoBrush);
            p.drawEllipse(r.eye.adjusted(3, 5, -3, -5));
        }
        p.setOpacity(l->locked ? 1.0 : 0.35);
        if (!drawIcon(p, l->locked ? QStringLiteral("actions/lock") : QStringLiteral("actions/unlock"), r.lock)) {
            p.setPen(c.text);
            p.setBrush(l->locked ? withAlpha(c.text, 120) : Qt::NoBrush);
            p.drawRect(r.lock.adjusted(4, 6, -4, -3));
        }
        p.setOpacity(1.0);
    }
    // Drop indicator
    if (m_layerDragActive && m_dropValid) {
        const int row = rowOfLayer(m_dropTarget);
        if (row >= 0) {
            const Layer *t = m_rows[row];
            const int y = tv.top() + row * kRowHeight - m_vbar->value();
            p.setBrush(Qt::NoBrush);
            if (m_dropPos == DropPos::Into) {
                p.setPen(QPen(c.accent, 2));
                p.drawRoundedRect(QRect(2, y + 1, m_treeWidth - 6, kRowHeight - 2), 4, 4);
            } else {
                const int x = 6 + (m_dropPos == DropPos::Below && t->isContainer() && t->expanded
                                          && !t->children.empty()
                                      ? t->depth() + 1
                                      : t->depth())
                        * 14;
                const int ly = m_dropPos == DropPos::Above ? y : y + kRowHeight - 1;
                p.setPen(QPen(c.accent, 2));
                p.drawLine(x, ly, m_treeWidth - 6, ly);
                p.setBrush(c.accent);
                p.drawEllipse(QPoint(x, ly), 3, 3);
            }
        }
    }
    p.restore();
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
    p.fillRect(gv, c.base);

    const int f0 = std::max(0, m_hbar->value() / fw);
    const int f1 = std::min(frames - 1, (m_hbar->value() + gv.width()) / fw);
    const int r0 = std::max(0, m_vbar->value() / kRowHeight);
    const int r1 = std::min(rowCount() - 1, (m_vbar->value() + gv.height()) / kRowHeight);

    // Beyond the end of the scene
    const int endX = frameX(frames);
    if (endX < gv.right())
        p.fillRect(QRect(std::max(endX, gv.left()), gv.top(), gv.right() - endX + 1, gv.height()),
            withAlpha(c.window, 140));

    // Row backgrounds
    const Uid curLayer = m_doc->currentLayerUid();
    for (int row = r0; row <= r1; ++row) {
        const int y = gv.top() + row * kRowHeight - m_vbar->value();
        const Layer *l = m_rows[row];
        if (l->uid == curLayer)
            p.fillRect(QRect(gv.left(), y, gv.width(), kRowHeight), withAlpha(c.accent, 22));
        else if (l->isContainer())
            p.fillRect(QRect(gv.left(), y, gv.width(), kRowHeight), withAlpha(c.panelAlt, 160));
        p.setPen(withAlpha(c.border, 110));
        p.drawLine(gv.left(), y + kRowHeight - 1, gv.right(), y + kRowHeight - 1);
    }
    // Vertical frame lines
    const int rowsBottom = std::min(gv.bottom(), gv.top() + rowCount() * kRowHeight - m_vbar->value());
    for (int f = f0; f <= f1 + 1; ++f) {
        const int x = frameX(f);
        const bool major = (f % 5) == 0;
        if (fw < 9 && !major)
            continue;
        p.setPen(withAlpha(c.border, major ? 150 : 70));
        p.drawLine(x, gv.top(), x, std::max(rowsBottom, gv.top()));
    }
    // Current frame column
    if (m_doc->currentFrame() >= f0 && m_doc->currentFrame() <= f1)
        p.fillRect(QRect(frameX(m_doc->currentFrame()), gv.top(), fw, gv.height()),
            withAlpha(c.accent, 34));

    // Selection
    const CellSelection &sel = m_doc->cellSelection();
    const int delta = m_drag == Drag::MoveCells ? m_dragDelta : 0;
    if (!sel.isEmpty()) {
        for (Uid uid : sel.layers) {
            const int row = rowOfLayer(uid);
            if (row < r0 || row > r1)
                continue;
            const int y = gv.top() + row * kRowHeight - m_vbar->value();
            const QRect sr(frameX(sel.from), y, (sel.to - sel.from + 1) * fw, kRowHeight);
            p.fillRect(sr, withAlpha(c.accent, 55));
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
                const int y = gv.top() + row * kRowHeight - m_vbar->value();
                p.setPen(QPen(c.accent, 1, Qt::DashLine));
                p.setBrush(withAlpha(c.accent, 30));
                p.drawRect(QRect(frameX(sel.to + 1), y, (m_fillTo - sel.to) * fw, kRowHeight - 1));
            }
        }
    }
    if (m_drag == Drag::RippleEdge) {
        const int row = rowOfLayer(m_rippleLayer);
        if (row >= r0 && row <= r1) {
            const int y = gv.top() + row * kRowHeight - m_vbar->value();
            p.setPen(QPen(c.accent, 2));
            p.drawLine(frameX(m_rippleEnd + 1), y, frameX(m_rippleEnd + 1), y + kRowHeight - 1);
        }
    }

    // Exposure + keyframes
    QFont nameFont = font();
    nameFont.setPixelSize(std::max(9, kRowHeight / 2 - 1));
    p.setFont(nameFont);
    for (int row = r0; row <= r1; ++row) {
        const Layer *l = m_rows[row];
        const int y = gv.top() + row * kRowHeight - m_vbar->value();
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
                if (!name.isEmpty()) {
                    const int x0 = frameX(s);
                    const int x1 = frameX(e + 1);
                    const QRectF block(x0 + 0.5, y + 3, x1 - x0 - 1, kRowHeight - 11);
                    p.setPen(Qt::NoPen);
                    p.setBrush(l->visible ? c.exposure : withAlpha(c.exposure, 110));
                    p.drawRoundedRect(block, 2, 2);
                    if (fw >= 12) {
                        p.setPen(c.accentText.isValid() && c.exposure.lightness() < 110
                                ? c.accentText
                                : (c.exposure.lightness() < 128 ? QColor(240, 240, 240)
                                                                : QColor(30, 30, 30)));
                        p.drawText(QRectF(x0 + 3, y + 3, std::max(1, (e - s + 1) * fw - 6), kRowHeight - 11),
                            Qt::AlignVCenter | Qt::AlignLeft,
                            p.fontMetrics().elidedText(name, Qt::ElideRight, std::max(1, (e - s + 1) * fw - 6)));
                    }
                    if (e > s) {
                        const QString shown = name;
                        const int tw = fw >= 12 ? p.fontMetrics().horizontalAdvance(shown) + 8 : 0;
                        const int hx0 = x0 + tw;
                        if (x1 - 4 > hx0) {
                            p.setPen(withAlpha(c.text, 90));
                            p.drawLine(hx0, y + 3 + (kRowHeight - 11) / 2, x1 - 4,
                                y + 3 + (kRowHeight - 11) / 2);
                        }
                    }
                    if (const Drawing *d = l->findDrawing(name)) {
                        if (d->retake) {
                            // "R" badge (retake), bottom right of the cel's first cell.
                            p.setPen(Qt::NoPen);
                            p.setBrush(QColor(210, 40, 60));
                            p.drawRoundedRect(QRectF(x0 + fw - 11, y + kRowHeight - 12, 10, 10), 2, 2);
                            QFont rf = p.font();
                            rf.setPixelSize(8);
                            rf.setBold(true);
                            p.save();
                            p.setFont(rf);
                            p.setPen(Qt::white);
                            p.drawText(QRectF(x0 + fw - 11, y + kRowHeight - 12, 10, 10),
                                Qt::AlignCenter, QStringLiteral("R"));
                            p.restore();
                        }
                        const QColor mc = markColor(d->mark);
                        if (mc.isValid()) {
                            const int cx = x0 + fw;
                            p.setPen(Qt::NoPen);
                            p.setBrush(mc);
                            p.drawPolygon(QPolygonF({ QPointF(cx - 7, y + 3), QPointF(cx - 1, y + 3),
                                QPointF(cx - 1, y + 9) }));
                        }
                    }
                }
                f = e + 1;
            }
        }
        // Keyframes
        const QList<int> keys = l->transform.keyFrames();
        if (!keys.isEmpty()) {
            p.setRenderHint(QPainter::Antialiasing, true);
            const double cy = l->isDrawingLayer() ? y + kRowHeight - 6.0 : y + kRowHeight / 2.0;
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
            const int y = gv.top() + row * kRowHeight - m_vbar->value();
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(c.accent, delta ? 1 : 1.5, delta ? Qt::DotLine : Qt::SolidLine));
            p.drawRect(QRect(frameX(sel.from), y, (sel.to - sel.from + 1) * fw, kRowHeight - 1));
            if (delta) {
                p.setPen(QPen(c.accent, 2));
                p.setBrush(withAlpha(c.accent, 50));
                p.drawRect(QRect(frameX(sel.from + delta), y, (sel.to - sel.from + 1) * fw,
                    kRowHeight - 1));
            }
        }
    }
    if (m_drag == Drag::MoveKey) {
        const int row = rowOfLayer(m_keyLayer);
        if (row >= 0) {
            const int y = gv.top() + row * kRowHeight - m_vbar->value();
            const Layer *l = m_rows[row];
            const double cy = l->isDrawingLayer() ? y + kRowHeight - 6.0 : y + kRowHeight / 2.0;
            p.setRenderHint(QPainter::Antialiasing, true);
            drawKeyShape(p, QPointF(frameX(m_keyFrom + m_dragDelta) + fw / 2.0, cy),
                keyInterpolation(l->transform, m_keyFrom), 4.5, c.accent);
            p.setRenderHint(QPainter::Antialiasing, false);
        }
    }
    // Playhead line
    const int cur = m_doc->currentFrame();
    p.setPen(QPen(c.accent, 1));
    p.drawLine(frameX(cur) + fw / 2, gv.top(), frameX(cur) + fw / 2, gv.bottom());
    // Scene end marker
    p.setPen(QPen(withAlpha(c.warning, 200), 1, Qt::DashLine));
    p.drawLine(endX, gv.top(), endX, gv.bottom());
    p.restore();
}

void TimelineView::paintRuler(QPainter &p) const
{
    const ThemeColors &c = Theme::colors();
    const QRect gv = gridViewport();
    const QRect rr(gv.left(), 0, width() - gv.left(), kRulerHeight);
    p.save();
    p.setClipRect(rr);
    p.fillRect(rr, c.panelAlt);
    const Scene &scene = m_doc->scene();
    const int fw = m_frameWidth;
    const int f0 = std::max(0, m_hbar->value() / fw);
    const int f1 = std::min(scene.frameCount - 1, (m_hbar->value() + gv.width()) / fw);
    // Play range
    if (m_playback && m_playback->rangeStart() >= 0 && m_playback->rangeEnd() >= m_playback->rangeStart()) {
        const int a = frameX(m_playback->rangeStart());
        const int b = frameX(m_playback->rangeEnd() + 1);
        p.fillRect(QRect(a, kRulerHeight - 6, b - a, 6), withAlpha(c.accent, 140));
    }
    QFont f = font();
    f.setPixelSize(10);
    p.setFont(f);
    const int step = fw < 12 ? 10 : 5;
    for (int fr = f0; fr <= f1; ++fr) {
        const int x = frameX(fr);
        const bool label = (fr + 1) % step == 0 || fr == 0;
        const bool major = (fr + 1) % 5 == 0;
        p.setPen(withAlpha(c.textDim, label ? 200 : (major ? 130 : 70)));
        p.drawLine(x + fw / 2, kRulerHeight - (label ? 8 : (major ? 5 : 3)), x + fw / 2,
            kRulerHeight - 1);
        if (label) {
            p.setPen(c.textDim);
            p.drawText(QRect(x - 10, 1, fw + 20, kRulerHeight - 9), Qt::AlignHCenter | Qt::AlignTop,
                QString::number(fr + 1));
        }
    }
    // Scene end
    const int endX = frameX(scene.frameCount);
    p.fillRect(QRect(endX, 0, width() - endX, kRulerHeight), withAlpha(c.window, 140));
    p.setPen(withAlpha(c.warning, 220));
    p.drawLine(endX, 0, endX, kRulerHeight);
    // Playhead
    const int cur = m_doc->currentFrame();
    const int px = frameX(cur) + fw / 2;
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(Qt::NoPen);
    p.setBrush(c.accent);
    p.drawRoundedRect(QRect(px - std::max(fw, 14) / 2, 0, std::max(fw, 14), 3), 1, 1);
    p.drawPolygon(QPolygonF({ QPointF(px - 5, 3), QPointF(px + 5, 3), QPointF(px, 10) }));
    p.setPen(QPen(c.accent, 1));
    p.drawLine(px, 10, px, kRulerHeight);
    p.setPen(c.border);
    p.setRenderHint(QPainter::Antialiasing, false);
    p.drawLine(rr.left(), kRulerHeight - 1, rr.right(), kRulerHeight - 1);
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
    if (!m_doc)
        return false;
    const CellSelection sel = m_doc->cellSelection();
    if (sel.isEmpty() || delta == 0)
        return false;
    const int n = m_doc->scene().frameCount;
    delta = std::max(delta, -sel.from);
    delta = std::min(delta, n - 1 - sel.to);
    if (delta == 0)
        return false;
    m_doc->beginMacro(tr("Move Cells"));
    for (Uid uid : sel.layers) {
        Layer *l = m_doc->scene().findLayer(uid);
        if (!l || !l->isDrawingLayer() || l->isEffectivelyLocked())
            continue;
        QVector<QString> exp = l->exposure;
        if (sel.to >= exp.size() || sel.to + delta >= exp.size())
            continue;
        const QVector<QString> block = exp.mid(sel.from, sel.to - sel.from + 1);
        for (int f = sel.from; f <= sel.to; ++f)
            exp[f].clear();
        for (int i = 0; i < block.size(); ++i)
            exp[sel.from + delta + i] = block[i];
        m_doc->setExposure(uid, exp, tr("Move Cells"));
    }
    m_doc->endMacro();
    CellSelection moved = sel;
    moved.from += delta;
    moved.to += delta;
    m_doc->setCellSelection(moved);
    m_doc->setCurrentFrame(clampFrame(m_doc->currentFrame() + delta));
    return true;
}

bool TimelineView::moveKeyframe(Uid layer, int from, int to)
{
    if (!m_doc)
        return false;
    Layer *l = m_doc->scene().findLayer(layer);
    to = clampFrame(to);
    if (!l || from == to || !l->transform.hasKeyAt(from))
        return false;
    m_doc->modifyTransform(layer, tr("Move Keyframe"), [from, to](LayerTransform &t) {
        for (AnimatedValue &v : t.channels) {
            if (!v.hasKey(from))
                continue;
            if (v.hasKey(to))
                v.removeKey(to);
            v.moveKey(from, to);
        }
    });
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
            kRowHeight - 2),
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
    return l && l->transform.hasKeyAt(frame);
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
    const int y = gv.top() + (lastRow + 1) * kRowHeight - m_vbar->value();
    const QRect r(x - 6, y - 6, 7, 7);
    return gv.contains(r.center()) ? r : QRect();
}

bool TimelineView::rippleEdgeAt(const QPoint &pos, Uid *layer, int *frame) const
{
    int row = 0, f = 0;
    if (!cellAt(pos, &row, &f))
        return false;
    const Layer *l = layerAtRow(row);
    if (!l || !l->isDrawingLayer() || f >= l->exposure.size() || l->exposure[f].isEmpty())
        return false;
    const int end = l->exposureStart(f) + l->exposureLength(f) - 1;
    if (end != f)
        return false;
    const int edge = frameX(end + 1);
    if (pos.x() >= edge || edge - pos.x() > 3)
        return false;
    if (layer)
        *layer = l->uid;
    if (frame)
        *frame = f;
    return true;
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

    if (std::abs(pos.x() - m_treeWidth) <= 3) {
        m_drag = Drag::ResizeTree;
        return;
    }
    if (pos.y() < kRulerHeight) {
        if (pos.x() >= m_treeWidth) {
            m_drag = Drag::Scrub;
            m_doc->setCurrentFrame(clampFrame(frameAtX(pos.x())));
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
    if (e->modifiers() == Qt::NoModifier || e->modifiers() == Qt::ControlModifier) {
        if (fillHandleRect().contains(pos)) {
            m_drag = Drag::FillHandle;
            m_fillTo = m_doc->cellSelection().to;
            return;
        }
        if (rippleEdgeAt(pos, &m_rippleLayer, &m_rippleFrame)) {
            m_drag = Drag::RippleEdge;
            m_rippleEnd = m_rippleFrame;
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
    const CellSelection &sel = m_doc->cellSelection();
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
    if (sel.contains(l->uid, frame) && (sel.to > sel.from || sel.layers.size() > 1)) {
        m_drag = Drag::MoveCells; // Becomes a plain click if it is not dragged
        return;
    }
    m_doc->setCurrentLayer(l->uid);
    m_doc->setCurrentFrame(frame);
    m_anchorRow = row;
    m_anchorFrame = frame;
    selectCells(row, frame, row, frame);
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
    const int local = pos.y() - (kRulerHeight + row * kRowHeight - m_vbar->value());
    const double frac = below ? 1.0 : double(local) / kRowHeight;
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
        if (std::abs(pos.x() - m_treeWidth) <= 3)
            setCursor(Qt::SplitHCursor);
        else if (fillHandleRect().contains(pos))
            setCursor(Qt::CrossCursor);
        else if (rippleEdgeAt(pos, nullptr, nullptr))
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
    case Drag::Scrub:
        m_doc->setCurrentFrame(clampFrame(frameAtX(pos.x())));
        break;
    case Drag::Select: {
        const QRect gv = gridViewport();
        // Auto-scroll while dragging outside the grid
        if (pos.x() > gv.right())
            m_hbar->setValue(m_hbar->value() + m_frameWidth);
        else if (pos.x() < gv.left())
            m_hbar->setValue(m_hbar->value() - m_frameWidth);
        if (pos.y() > gv.bottom())
            m_vbar->setValue(m_vbar->value() + kRowHeight / 2);
        else if (pos.y() < gv.top())
            m_vbar->setValue(m_vbar->value() - kRowHeight / 2);
        const int row = clampRow(rowAtY(std::clamp(pos.y(), gv.top(), std::max(gv.top(), gv.bottom()))));
        const int frame = clampFrame(frameAtX(std::clamp(pos.x(), gv.left(), std::max(gv.left(), gv.right()))));
        if (m_anchorRow >= 0)
            selectCells(m_anchorRow, m_anchorFrame, row, frame);
        break;
    }
    case Drag::MoveCells:
    case Drag::MoveKey: {
        if ((pos - m_pressPos).manhattanLength() < 3 && m_dragDelta == 0)
            break;
        int d = frameAtX(pos.x()) - m_pressFrame;
        if (m_drag == Drag::MoveCells) {
            const CellSelection &sel = m_doc->cellSelection();
            d = std::max(d, -sel.from);
            d = std::min(d, m_doc->scene().frameCount - 1 - sel.to);
        } else {
            d = clampFrame(m_keyFrom + d) - m_keyFrom;
        }
        if (d != m_dragDelta) {
            m_dragDelta = d;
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
    case Drag::RippleEdge:
        m_doc->rippleCel(m_rippleLayer, m_rippleFrame, m_rippleEnd,
            bool(e->modifiers() & Qt::ControlModifier));
        update();
        break;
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
        const int d = m_dragDelta;
        m_dragDelta = 0;
        if (d != 0) {
            moveSelectedCells(d);
        } else {
            // Plain click inside the selection: select just that cell
            int row = 0, frame = 0;
            if (cellAt(e->position().toPoint(), &row, &frame)) {
                m_doc->setCurrentLayer(layerAtRow(row)->uid);
                m_doc->setCurrentFrame(frame);
                m_anchorRow = row;
                m_anchorFrame = frame;
                selectCells(row, frame, row, frame);
            }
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
    if (pos.x() < m_treeWidth && pos.y() >= kRulerHeight) {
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
    } else if ((e->modifiers() & Qt::ShiftModifier) || (ad.x() != 0 && ad.y() == 0)) {
        const int d = ad.x() != 0 ? ad.x() : ad.y();
        m_hbar->setValue(m_hbar->value() - d / 120 * m_frameWidth * 3);
    } else {
        m_vbar->setValue(m_vbar->value() - ad.y() / 120 * kRowHeight);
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
            const auto text = celPreview(m_doc->scene(), layerAtRow(row), frame);
            QToolTip::showText(help->globalPos(), text, this);
            return true;
        }
    }
    if (e->type() == QEvent::ShortcutOverride) {
        const auto *ke = static_cast<QKeyEvent *>(e);
        const int k = ke->key();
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
    if (pos.y() < kRulerHeight)
        return;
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
    QMenu menu(this);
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
    cmd(&menu, "timeline.removeCells", tr("Remove Cells"), [doc]() {
        forSelectedDrawingLayers(doc, tr("Remove Cells"), [doc](Layer *ly, int from, int to) {
            doc->removeCells(ly->uid, from, to - from + 1);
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
    menu.addAction(icon(QStringLiteral("actions/keyframe")), tr("Insert Keyframe"),
        [doc, forKeyLayers]() {
            forKeyLayers(tr("Insert Keyframe"), [doc](Uid u, int f) { doc->insertKeyframe(u, f); });
        });
    menu.addAction(icon(QStringLiteral("actions/keyframe-remove")), tr("Delete Keyframe"),
        [doc, forKeyLayers]() {
            forKeyLayers(tr("Delete Keyframe"), [doc](Uid u, int f) { doc->removeKeyframes(u, f); });
        });
    QMenu *interp = menu.addMenu(tr("Interpolation"));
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
                if (ly && ly->transform.hasKeyAt(f))
                    doc->setKeyInterpolation(u, f, i);
            });
        });
    }
    menu.exec(globalPos);
}

} // namespace wp
