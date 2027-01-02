// Function Curves: graph editor for layer and camera transform channels.

#include "core/rig/Rig.h"
#include "widgets/KeyUtil.h"
#include "panels/functions/FunctionCurvesPanel.h"
#include "core/EaseShapes.h"

#include "app/Theme.h"
#include "core/Document.h"

#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QContextMenuEvent>
#include <QDoubleSpinBox>
#include <QFontMetrics>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLabel>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QSpinBox>
#include <QSplitter>
#include <QToolBar>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>

namespace wp {

namespace {

    constexpr int kIdRole = Qt::UserRole + 1;
    constexpr double kEasePresetPercent = 66.0;

    double niceStep(double raw)
    {
        if (!(raw > 0) || !std::isfinite(raw))
            return 1.0;
        const double base = std::pow(10.0, std::floor(std::log10(raw)));
        const double f = raw / base;
        const double nf = f <= 1.0 ? 1.0 : f <= 2.0 ? 2.0 : f <= 5.0 ? 5.0 : 10.0;
        return nf * base;
    }

    // Sets ease handles on a key; negative percentages leave that side alone.
    void easeKey(AnimatedValue &a, int frame, double outPct, double inPct)
    {
        const Keyframe *kp = a.key(frame);
        if (!kp)
            return;
        Keyframe k = *kp;
        const int prev = a.previousKeyFrame(frame);
        const int next = a.nextKeyFrame(frame);
        if (outPct >= 0 && next >= 0) {
            k.outHandle = QPointF((next - frame) * std::clamp(outPct, 0.0, 100.0) / 100.0, 0.0);
            k.interp = Interpolation::Smooth;
        }
        k.autoTangents = false;
        if (inPct >= 0 && prev >= 0)
            k.inHandle = QPointF(-(frame - prev) * std::clamp(inPct, 0.0, 100.0) / 100.0, 0.0);
        a.setKey(k);
        if (inPct >= 0 && prev >= 0) {
            const Keyframe *pk = a.key(prev);
            if (pk && pk->interp != Interpolation::Smooth)
                a.setInterpolation(prev, Interpolation::Smooth);
        }
    }

    // Handles lying on the straight line to the neighbours (a linear-looking Bezier).
    void chordKey(AnimatedValue &a, int frame)
    {
        const Keyframe *kp = a.key(frame);
        if (!kp)
            return;
        Keyframe k = *kp;
        const int prev = a.previousKeyFrame(frame);
        const int next = a.nextKeyFrame(frame);
        if (next >= 0) {
            const Keyframe *n = a.key(next);
            k.outHandle = QPointF((next - frame) / 3.0, (n->value - k.value) / 3.0);
            k.interp = Interpolation::Smooth;
        }
        if (prev >= 0) {
            const Keyframe *p = a.key(prev);
            k.inHandle = QPointF(-(frame - prev) / 3.0, -(k.value - p->value) / 3.0);
        }
        k.autoTangents = false;
        a.setKey(k);
        if (prev >= 0)
            a.setInterpolation(prev, Interpolation::Smooth);
    }

    AnimatedValue &chan(LayerTransform &t, int id)
    {
        return t.channel(FunctionCurvesPanel::channelOf(id));
    }

} // namespace

// ---------------------------------------------------------------------------
// GraphView

class GraphView : public QWidget {
    Q_OBJECT

public:
    explicit GraphView(FunctionCurvesPanel *panel)
        : QWidget(panel)
        , m_panel(panel)
    {
        setFocusPolicy(Qt::StrongFocus);
        setMinimumSize(160, 90);
        setMouseTracking(false);
    }

    void requestFit() { m_pendingFit = true; update(); }

    void frameAll()
    {
        const QRectF plot = plotRect();
        if (plot.width() < 10 || plot.height() < 10) {
            m_pendingFit = true;
            return;
        }
        m_pendingFit = false;
        double f0 = 1e18, f1 = -1e18, v0 = 1e18, v1 = -1e18;
        bool any = false;
        for (int id : m_panel->visibleChannels()) {
            const AnimatedValue *av = m_panel->animatedValue(id);
            if (!av)
                continue;
            if (!av->isAnimated()) {
                v0 = std::min(v0, av->baseValue());
                v1 = std::max(v1, av->baseValue());
                any = true;
                continue;
            }
            any = true;
            const int first = av->keys().firstKey(), last = av->keys().lastKey();
            f0 = std::min<double>(f0, first);
            f1 = std::max<double>(f1, last);
            const int steps = 200;
            for (int i = 0; i <= steps; ++i) {
                const double v = av->valueAt(first + double(last - first) * i / steps);
                v0 = std::min(v0, v);
                v1 = std::max(v1, v);
            }
            for (auto it = av->keys().cbegin(); it != av->keys().cend(); ++it) {
                v0 = std::min(v0, it->value);
                v1 = std::max(v1, it->value);
            }
        }
        const int frameCount = std::max(1, m_panel->m_doc->scene().frameCount);
        if (!any) {
            f0 = 0;
            f1 = frameCount;
            v0 = 0;
            v1 = 100;
        }
        if (f0 > f1) { // Only static channels: show the whole scene
            f0 = 0;
            f1 = frameCount;
        }
        if (f1 - f0 < 1.0) {
            f0 -= 5;
            f1 += 5;
        }
        if (v1 - v0 < 1e-9) {
            const double pad = std::max(1.0, std::abs(v0) * 0.1);
            v0 -= pad;
            v1 += pad;
        }
        const double fp = (f1 - f0) * 0.06, vp = (v1 - v0) * 0.12;
        f0 -= fp;
        f1 += fp;
        v0 -= vp;
        v1 += vp;
        m_sx = plot.width() / (f1 - f0);
        m_x0 = f0;
        m_sy = plot.height() / (v1 - v0);
        m_y1 = v1;
        update();
    }

    // Test/inspection helpers.
    double frameAtX(double x) const { return m_x0 + (x - plotRect().left()) / m_sx; }
    double valueAtY(double y) const { return m_y1 - (y - plotRect().top()) / m_sy; }
    double xOfFrame(double f) const { return plotRect().left() + (f - m_x0) * m_sx; }
    double yOfValue(double v) const { return plotRect().top() + (m_y1 - v) * m_sy; }

protected:
    static constexpr int kRuler = 22;
    static constexpr int kLeft = 52;

    QRectF plotRect() const
    {
        return QRectF(kLeft, kRuler, std::max(1, width() - kLeft - 6), std::max(1, height() - kRuler - 4));
    }

    bool event(QEvent *e) override
    {
        if (e->type() == QEvent::ShortcutOverride) {
            auto *ke = static_cast<QKeyEvent *>(e);
            const int k = ke->key();
            if (isPlainKey(ke)
                && (k == Qt::Key_Delete || k == Qt::Key_Backspace || k == Qt::Key_Space
                    || (k == Qt::Key_F && !(ke->modifiers() & ~Qt::ShiftModifier)))) {
                e->accept();
                return true;
            }
        }
        return QWidget::event(e);
    }

    void keyPressEvent(QKeyEvent *e) override
    {
        if (e->key() == Qt::Key_F && !(e->modifiers() & (Qt::ControlModifier | Qt::AltModifier))) {
            frameAll();
        } else if (e->key() == Qt::Key_Delete || e->key() == Qt::Key_Backspace) {
            m_panel->deleteSelectedKeys();
        } else if (e->key() == Qt::Key_Space) {
            if (!e->isAutoRepeat()) {
                m_space = true;
                setCursor(Qt::OpenHandCursor);
            }
        } else {
            QWidget::keyPressEvent(e);
            return;
        }
        e->accept();
    }

    void keyReleaseEvent(QKeyEvent *e) override
    {
        if (e->key() == Qt::Key_Space && !e->isAutoRepeat()) {
            m_space = false;
            if (m_mode != Mode::Pan)
                unsetCursor();
        }
        QWidget::keyReleaseEvent(e);
    }

    void focusOutEvent(QFocusEvent *e) override
    {
        m_space = false;
        if (m_mode == Mode::None)
            unsetCursor();
        QWidget::focusOutEvent(e);
    }

    void wheelEvent(QWheelEvent *e) override
    {
        const QPoint ad = e->angleDelta();
        const double delta = ad.y() != 0 ? ad.y() : ad.x();
        if (delta == 0)
            return;
        const double f = std::pow(1.0015, delta);
        const QPointF pos = e->position();
        const bool ctrl = e->modifiers() & Qt::ControlModifier;
        const bool shift = e->modifiers() & Qt::ShiftModifier;
        if (!shift) { // time
            const double anchor = frameAtX(pos.x());
            m_sx = std::clamp(m_sx * f, 0.02, 500.0);
            m_x0 = anchor - (pos.x() - plotRect().left()) / m_sx;
        }
        if (!ctrl) { // value
            const double anchor = valueAtY(pos.y());
            m_sy = std::clamp(m_sy * f, 1e-5, 1e6);
            m_y1 = anchor + (pos.y() - plotRect().top()) / m_sy;
        }
        update();
        e->accept();
    }

    void paintEvent(QPaintEvent *) override
    {
        if (m_pendingFit)
            frameAll();
        const ThemeColors &c = Theme::colors();
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.fillRect(rect(), c.base);
        const QRectF plot = plotRect();
        const QFontMetrics fm(font());

        // Out-of-range shading (before frame 0, after the last frame).
        const int frameCount = m_panel->m_doc->scene().frameCount;
        QColor shade = c.window;
        shade.setAlpha(120);
        const double xStart = xOfFrame(0), xEnd = xOfFrame(frameCount);
        if (xStart > plot.left())
            p.fillRect(QRectF(plot.left(), plot.top(), std::min(xStart, plot.right()) - plot.left(),
                           plot.height()),
                shade);
        if (xEnd < plot.right())
            p.fillRect(QRectF(std::max(xEnd, plot.left()), plot.top(),
                           plot.right() - std::max(xEnd, plot.left()), plot.height()),
                shade);

        QColor grid = c.border;
        grid.setAlpha(110);
        QColor gridMajor = c.border;
        QColor dim = c.textDim;

        // Horizontal grid + value labels.
        const double vTop = valueAtY(plot.top()), vBottom = valueAtY(plot.bottom());
        const double vStep = niceStep(54.0 / m_sy);
        const int decimals = std::clamp(int(-std::floor(std::log10(vStep))), 0, 6);
        p.setFont(font());
        for (double v = std::ceil(vBottom / vStep) * vStep; v <= vTop + vStep * 1e-6; v += vStep) {
            const double y = std::round(yOfValue(v)) + 0.5;
            p.setPen(QPen(std::abs(v) < vStep * 1e-6 ? gridMajor : grid, 1));
            p.drawLine(QPointF(plot.left(), y), QPointF(plot.right(), y));
            p.setPen(dim);
            p.drawText(QRectF(0, y - 8, kLeft - 6, 16), Qt::AlignRight | Qt::AlignVCenter,
                QString::number(v == 0 ? 0.0 : v, 'f', decimals));
        }

        // Vertical grid + ruler.
        const double f0 = frameAtX(plot.left()), f1 = frameAtX(plot.right());
        const int step = std::max(1, int(niceStep(64.0 / m_sx)));
        p.fillRect(QRectF(0, 0, width(), kRuler), c.panelAlt);
        if (m_sx >= 14) {
            p.setPen(QPen(grid, 1));
            for (int f = std::max(0, int(std::floor(f0))); f <= f1; ++f) {
                const double x = std::round(xOfFrame(f)) + 0.5;
                p.drawLine(QPointF(x, plot.top()), QPointF(x, plot.bottom()));
            }
        }
        for (int n = (int(std::floor((f0 + 1) / step))) * step; n <= f1 + 1; n += step) {
            const int f = n - 1;
            if (f < 0)
                continue;
            const double x = std::round(xOfFrame(f)) + 0.5;
            p.setPen(QPen(gridMajor, 1));
            p.drawLine(QPointF(x, plot.top()), QPointF(x, plot.bottom()));
            p.setPen(dim);
            p.drawLine(QPointF(x, kRuler - 6), QPointF(x, kRuler));
            p.drawText(QRectF(x + 3, 0, 60, kRuler - 4), Qt::AlignLeft | Qt::AlignVCenter,
                QString::number(n));
        }
        p.setPen(c.border);
        p.drawLine(QPointF(0, kRuler - 0.5), QPointF(width(), kRuler - 0.5));

        // Curves.
        p.save();
        p.setClipRect(plot);
        const QVector<int> visible = m_panel->visibleChannels();
        for (int id : visible)
            paintCurve(p, id);
        for (int id : visible)
            paintKeys(p, id);

        // Current frame.
        const int cur = m_panel->m_doc->currentFrame();
        const double cx = std::round(xOfFrame(cur)) + 0.5;
        p.setPen(QPen(c.accent, 1.5));
        p.drawLine(QPointF(cx, plot.top()), QPointF(cx, plot.bottom()));

        if (m_mode == Mode::Marquee && m_moved) {
            QColor fill = c.accent;
            fill.setAlpha(40);
            const QRectF r = QRectF(m_press, m_last).normalized();
            p.fillRect(r, fill);
            p.setPen(QPen(c.accent, 1, Qt::DashLine));
            p.setBrush(Qt::NoBrush);
            p.drawRect(r);
        }
        p.restore();

        // Current frame marker in the ruler.
        p.setPen(Qt::NoPen);
        p.setBrush(c.accent);
        QPolygonF tri;
        tri << QPointF(cx - 5, kRuler - 9) << QPointF(cx + 5, kRuler - 9) << QPointF(cx, kRuler - 1);
        p.drawPolygon(tri);

        if (visible.isEmpty()) {
            p.setPen(dim);
            p.drawText(plot.adjusted(16, 16, -16, -16), Qt::AlignCenter | Qt::TextWordWrap,
                tr("No curves shown. Tick a channel on the left, or animate the layer."));
        }
    }

    void mousePressEvent(QMouseEvent *e) override
    {
        setFocus(Qt::MouseFocusReason);
        m_press = m_last = e->position();
        m_moved = false;
        m_mode = Mode::None;
        if (e->button() == Qt::MiddleButton || (e->button() == Qt::LeftButton && m_space)) {
            m_mode = Mode::Pan;
            setCursor(Qt::ClosedHandCursor);
            return;
        }
        if (e->button() != Qt::LeftButton)
            return;
        if (m_press.y() < kRuler) {
            m_mode = Mode::Scrub;
            scrubTo(m_press.x());
            return;
        }
        if (!plotRect().contains(m_press))
            return;

        // Handles of selected Smooth keys.
        for (const KeyId &k : m_panel->selectedKeys()) {
            QPointF in, out;
            bool hasIn = false, hasOut = false;
            handlePoints(k, &in, &out, &hasIn, &hasOut);
            if (hasOut && dist(out, m_press) <= 7) {
                startHandleDrag(k, true);
                return;
            }
            if (hasIn && dist(in, m_press) <= 7) {
                startHandleDrag(k, false);
                return;
            }
        }
        const bool shift = e->modifiers() & Qt::ShiftModifier;
        KeyId hit;
        if (hitKey(m_press, &hit)) {
            if (shift && m_panel->isSelected(hit)) {
                QVector<KeyId> rest = m_panel->selectedKeys();
                rest.removeAll(hit);
                m_panel->selectKeys(rest, false);
                return;
            }
            if (!m_panel->isSelected(hit) || !shift)
                if (!m_panel->isSelected(hit))
                    m_panel->selectKey(hit, shift);
            m_panel->setFocusChannel(hit.channel);
            m_mode = Mode::KeyDrag;
            m_dragKey = m_panel->nextDragKey();
            m_appliedF = 0;
            m_appliedV = 0;
            m_lock = 0;
            return;
        }
        m_mode = Mode::Marquee;
        m_marqueeAdd = shift;
    }

    void mouseMoveEvent(QMouseEvent *e) override
    {
        const QPointF pos = e->position();
        if (!(e->buttons() & (Qt::LeftButton | Qt::MiddleButton)) || m_mode == Mode::None) {
            m_last = pos;
            return;
        }
        if (!m_moved && dist(pos, m_press) < 3 && m_mode != Mode::Scrub)
            return;
        m_moved = true;
        switch (m_mode) {
        case Mode::Pan:
            m_x0 -= (pos.x() - m_last.x()) / m_sx;
            m_y1 += (pos.y() - m_last.y()) / m_sy;
            update();
            break;
        case Mode::Scrub:
            scrubTo(pos.x());
            break;
        case Mode::Marquee:
            update();
            break;
        case Mode::KeyDrag: {
            double dx = pos.x() - m_press.x(), dy = pos.y() - m_press.y();
            if (e->modifiers() & Qt::ShiftModifier) {
                if (m_lock == 0 && (std::abs(dx) > 4 || std::abs(dy) > 4))
                    m_lock = std::abs(dx) >= std::abs(dy) ? 1 : 2;
                if (m_lock == 1)
                    dy = 0;
                else if (m_lock == 2)
                    dx = 0;
            } else {
                m_lock = 0;
            }
            const int tf = int(std::lround(dx / m_sx));
            const double tv = -dy / m_sy;
            const int df = m_panel->moveKeys(tf - m_appliedF, tv - m_appliedV, m_dragKey);
            m_appliedF += df;
            m_appliedV = tv;
            update();
            break;
        }
        case Mode::Handle: {
            const AnimatedValue *av = m_panel->animatedValue(m_handleKey.channel);
            const Keyframe *k = av ? av->key(m_handleKey.frame) : nullptr;
            if (k) {
                const QPointF rel(frameAtX(pos.x()) - k->frame, valueAtY(pos.y()) - k->value);
                m_panel->setHandle(m_handleKey, m_handleOut, rel, e->modifiers() & Qt::AltModifier,
                    m_dragKey);
            }
            update();
            break;
        }
        default:
            break;
        }
        m_last = pos;
    }

    void mouseReleaseEvent(QMouseEvent *e) override
    {
        if (m_mode == Mode::Marquee) {
            if (m_moved) {
                const QRectF r = QRectF(m_press, e->position()).normalized();
                QVector<KeyId> inside;
                for (int id : m_panel->visibleChannels()) {
                    const AnimatedValue *av = m_panel->animatedValue(id);
                    if (!av)
                        continue;
                    for (auto it = av->keys().cbegin(); it != av->keys().cend(); ++it)
                        if (r.contains(QPointF(xOfFrame(it.key()), yOfValue(it->value))))
                            inside.push_back({ id, it.key() });
                }
                m_panel->selectKeys(inside, m_marqueeAdd);
            } else if (!m_marqueeAdd) {
                m_panel->clearSelection();
            }
        }
        if (m_mode == Mode::Pan && !m_space)
            unsetCursor();
        else if (m_mode == Mode::Pan)
            setCursor(Qt::OpenHandCursor);
        m_mode = Mode::None;
        m_moved = false;
        update();
    }

    void mouseDoubleClickEvent(QMouseEvent *e) override
    {
        if (e->button() != Qt::LeftButton)
            return;
        const QPointF pos = e->position();
        if (!plotRect().contains(pos))
            return;
        KeyId hit;
        if (hitKey(pos, &hit))
            return;
        const int frame = int(std::lround(frameAtX(pos.x())));
        if (frame < 0)
            return;
        // Nearest visible curve to the cursor.
        int best = -1;
        double bestD = 8.0;
        for (int id : m_panel->visibleChannels()) {
            const AnimatedValue *av = m_panel->animatedValue(id);
            if (!av || av->hasKey(frame))
                continue;
            const double d = std::abs(yOfValue(av->valueAt(frame)) - pos.y());
            if (d < bestD) {
                bestD = d;
                best = id;
            }
        }
        if (best >= 0)
            m_panel->addKey(best, frame);
    }

    void contextMenuEvent(QContextMenuEvent *e) override
    {
        KeyId hit;
        if (hitKey(e->pos(), &hit) && !m_panel->isSelected(hit))
            m_panel->selectKey(hit, false);
        QMenu menu(this);
        QMenu *interp = menu.addMenu(tr("Interpolation"));
        interp->addAction(m_panel->m_actSmooth);
        interp->addAction(m_panel->m_actLinear);
        interp->addAction(m_panel->m_actConstant);
        QMenu *ease = menu.addMenu(tr("Ease"));
        ease->addAction(m_panel->m_actEaseIn);
        ease->addAction(m_panel->m_actEaseOut);
        ease->addAction(m_panel->m_actEaseInOut);
        ease->addAction(m_panel->m_actEaseLinear);
        ease->addAction(m_panel->m_actBounce);
        ease->addAction(m_panel->m_actElastic);
        QMenu *stepMenu = menu.addMenu(tr("Step"));
        for (int n : { 1, 2, 3, 4 }) {
            QAction *a = stepMenu->addAction(n == 1 ? tr("Smooth (no step)") : tr("On %1s").arg(n));
            connect(a, &QAction::triggered, this, [this, n]() { m_panel->setStep(n); });
        }
        menu.addAction(m_panel->m_actAuto);
        menu.addAction(m_panel->m_actFlatten);
        menu.addSeparator();
        menu.addAction(m_panel->m_actFrameAll);
        menu.addAction(m_panel->m_actDelete);
        menu.exec(e->globalPos());
    }

private:
    enum class Mode { None, Pan, Scrub, Marquee, KeyDrag, Handle };

    static double dist(const QPointF &a, const QPointF &b)
    {
        return std::hypot(a.x() - b.x(), a.y() - b.y());
    }

    void scrubTo(double x)
    {
        const int frame = int(std::lround(frameAtX(x)));
        const int maxFrame = std::max(0, m_panel->m_doc->scene().frameCount - 1);
        m_panel->m_doc->setCurrentFrame(std::clamp(frame, 0, maxFrame));
    }

    void startHandleDrag(const KeyId &k, bool out)
    {
        m_mode = Mode::Handle;
        m_handleKey = k;
        m_handleOut = out;
        m_dragKey = m_panel->nextDragKey();
    }

    bool hitKey(const QPointF &pos, KeyId *out) const
    {
        double best = 7.5;
        bool found = false;
        const QVector<int> vis = m_panel->visibleChannels();
        for (int id : vis) {
            const AnimatedValue *av = m_panel->animatedValue(id);
            if (!av)
                continue;
            for (auto it = av->keys().cbegin(); it != av->keys().cend(); ++it) {
                const double d = dist(QPointF(xOfFrame(it.key()), yOfValue(it->value)), pos);
                const bool selectedBonus = m_panel->isSelected({ id, it.key() });
                if (d < best || (found && d <= best && selectedBonus)) {
                    best = d;
                    *out = { id, it.key() };
                    found = true;
                }
            }
        }
        return found;
    }

    void handlePoints(const KeyId &k, QPointF *in, QPointF *out, bool *hasIn, bool *hasOut) const
    {
        *hasIn = *hasOut = false;
        const AnimatedValue *av = m_panel->animatedValue(k.channel);
        const Keyframe *kf = av ? av->key(k.frame) : nullptr;
        if (!kf || kf->interp != Interpolation::Smooth)
            return;
        const int prev = av->previousKeyFrame(k.frame);
        const int next = av->nextKeyFrame(k.frame);
        if (next >= 0) {
            *hasOut = true;
            *out = QPointF(xOfFrame(k.frame + kf->outHandle.x()), yOfValue(kf->value + kf->outHandle.y()));
        }
        if (prev >= 0 && av->key(prev)->interp == Interpolation::Smooth) {
            *hasIn = true;
            *in = QPointF(xOfFrame(k.frame + kf->inHandle.x()), yOfValue(kf->value + kf->inHandle.y()));
        }
    }

    void paintCurve(QPainter &p, int id)
    {
        const AnimatedValue *av = m_panel->animatedValue(id);
        if (!av)
            return;
        const QRectF plot = plotRect();
        QColor col = FunctionCurvesPanel::channelColor(id);
        const bool focus = m_panel->focusChannel() == id;
        const bool dimmed = m_panel->focusChannel() >= 0 && !focus;
        if (dimmed)
            col.setAlpha(150);
        QPen pen(col, focus ? 2.4 : 1.6);
        pen.setJoinStyle(Qt::RoundJoin);
        if (!av->isAnimated()) {
            pen.setStyle(Qt::DashLine);
            pen.setWidthF(1.2);
            p.setPen(pen);
            const double y = yOfValue(av->baseValue());
            p.drawLine(QPointF(plot.left(), y), QPointF(plot.right(), y));
            return;
        }
        p.setPen(pen);
        p.setBrush(Qt::NoBrush);
        QPainterPath path;
        const auto &keys = av->keys();
        auto it = keys.cbegin();
        path.moveTo(plot.left() - 2, yOfValue(it->value));
        path.lineTo(xOfFrame(it.key()), yOfValue(it->value));
        for (; std::next(it) != keys.cend(); ++it) {
            const Keyframe &a = it.value();
            const auto nextIt = std::next(it);
            const Keyframe &b = nextIt.value();
            const QPointF pb(xOfFrame(b.frame), yOfValue(b.value));
            switch (a.interp) {
            case Interpolation::Constant:
                path.lineTo(pb.x(), yOfValue(a.value));
                path.lineTo(pb);
                break;
            case Interpolation::Linear:
                path.lineTo(pb);
                break;
            case Interpolation::Smooth: {
                const double span = b.frame - a.frame;
                // Sub-frame sampling, about 3 px per sample.
                const int steps = std::clamp(int(std::ceil(span * m_sx / 3.0)), 4, 600);
                for (int i = 1; i < steps; ++i) {
                    const double f = a.frame + span * i / steps;
                    path.lineTo(xOfFrame(f), yOfValue(av->valueAt(f)));
                }
                path.lineTo(pb);
                break;
            }
            }
        }
        path.lineTo(plot.right() + 2, yOfValue(keys.last().value));
        p.drawPath(path);
    }

    void paintKeys(QPainter &p, int id)
    {
        const AnimatedValue *av = m_panel->animatedValue(id);
        if (!av || !av->isAnimated())
            return;
        const ThemeColors &c = Theme::colors();
        const QColor col = FunctionCurvesPanel::channelColor(id);
        const QRectF plot = plotRect().adjusted(-10, -10, 10, 10);
        for (auto it = av->keys().cbegin(); it != av->keys().cend(); ++it) {
            const KeyId kid { id, it.key() };
            const QPointF pt(xOfFrame(it.key()), yOfValue(it->value));
            const bool sel = m_panel->isSelected(kid);
            if (sel) {
                QPointF in, out;
                bool hasIn, hasOut;
                handlePoints(kid, &in, &out, &hasIn, &hasOut);
                p.setPen(QPen(col, 1));
                p.setBrush(c.base);
                for (int side = 0; side < 2; ++side) {
                    if (!(side ? hasOut : hasIn))
                        continue;
                    const QPointF h = side ? out : in;
                    p.drawLine(pt, h);
                    p.drawEllipse(h, 3.5, 3.5);
                }
            }
            if (!plot.contains(pt))
                continue;
            p.setPen(QPen(sel ? c.accentText : c.panel, 1.2));
            p.setBrush(sel ? c.accent : col);
            const double r = sel ? 5.0 : 4.2;
            switch (it->interp) {
            case Interpolation::Constant:
                p.drawRect(QRectF(pt.x() - r, pt.y() - r, 2 * r, 2 * r));
                break;
            case Interpolation::Linear: {
                QPolygonF tri;
                tri << QPointF(pt.x(), pt.y() - r - 1) << QPointF(pt.x() + r + 1, pt.y() + r)
                    << QPointF(pt.x() - r - 1, pt.y() + r);
                p.drawPolygon(tri);
                break;
            }
            case Interpolation::Smooth:
                p.drawEllipse(pt, r, r);
                break;
            }
        }
    }

    FunctionCurvesPanel *m_panel;
    double m_x0 = 0, m_sx = 10; // Frame at the plot's left edge, pixels per frame
    double m_y1 = 100, m_sy = 2; // Value at the plot's top edge, pixels per value unit
    bool m_pendingFit = true;
    bool m_space = false;
    Mode m_mode = Mode::None;
    QPointF m_press, m_last;
    bool m_moved = false;
    bool m_marqueeAdd = false;
    QString m_dragKey;
    int m_appliedF = 0;
    double m_appliedV = 0;
    int m_lock = 0;
    KeyId m_handleKey;
    bool m_handleOut = false;
};

// ---------------------------------------------------------------------------
// Panel: static helpers

const QVector<Channel> &FunctionCurvesPanel::cameraChannels()
{
    static const QVector<Channel> list { Channel::PosX, Channel::PosY, Channel::ScaleX,
        Channel::Rotation };
    return list;
}

int FunctionCurvesPanel::cameraChannelId(Channel c)
{
    const int i = int(cameraChannels().indexOf(c));
    return i < 0 ? -1 : kCameraBase + i;
}

Channel FunctionCurvesPanel::channelOf(int id)
{
    if (id >= kRigBase)
        return Channel::Rotation;
    if (id >= kCameraBase)
        return cameraChannels().value(id - kCameraBase, Channel::PosX);
    return Channel(std::clamp(id, 0, kChannelCount - 1));
}

QString FunctionCurvesPanel::channelLabel(int id)
{
    if (isCameraChannel(id) && channelOf(id) == Channel::ScaleX)
        return QCoreApplication::translate("wp::FunctionCurvesPanel", "Zoom");
    return channelName(channelOf(id));
}

QColor FunctionCurvesPanel::channelColor(int id)
{
    static const char *colors[] = { "#f0616d", "#5fcf80", "#5aa9f5", "#f2b84b", "#b58cf2",
        "#4fd1c5", "#f08c4b", "#c4d65c", "#e879b9", "#9aa5b8", "#ff7b72", "#7ee787", "#79c0ff",
        "#ffa657" };
    if (id >= kRigBase)
        return QColor(QLatin1String(colors[(id - kRigBase) % 10]));
    const int idx = isCameraChannel(id) ? 10 + std::clamp(id - kCameraBase, 0, 3)
                                        : std::clamp(id, 0, 9);
    return QColor(QLatin1String(colors[idx]));
}

// ---------------------------------------------------------------------------
// Panel

FunctionCurvesPanel::FunctionCurvesPanel(const AppContext &ctx, QWidget *parent)
    : QWidget(parent)
    , m_doc(ctx.doc)
{
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    m_toolbar = new QToolBar(this);
    m_toolbar->setIconSize(QSize(16, 16));
    m_toolbar->setToolButtonStyle(Qt::ToolButtonIconOnly);
    m_toolbar->setMovable(false);
    root->addWidget(m_toolbar);

    auto *split = new QSplitter(Qt::Horizontal, this);
    split->setChildrenCollapsible(false);
    root->addWidget(split, 1);

    m_tree = new QTreeWidget(split);
    m_tree->setHeaderHidden(true);
    m_tree->setColumnCount(2);
    m_tree->setRootIsDecorated(false);
    m_tree->setIndentation(10);
    m_tree->setFrameShape(QFrame::NoFrame);
    m_tree->setUniformRowHeights(true);
    m_tree->header()->setStretchLastSection(false);
    m_tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_tree->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    m_tree->setMinimumWidth(110);
    m_graph = new GraphView(this);
    split->addWidget(m_graph);
    split->setStretchFactor(0, 0);
    split->setStretchFactor(1, 1);
    split->setSizes({ 150, 600 });

    auto make = [this](const QString &text, const QString &iconName, bool checkable = false) {
        auto *a = new QAction(text, this);
        a->setProperty("iconName", iconName);
        a->setToolTip(text);
        a->setCheckable(checkable);
        return a;
    };
    m_actSmooth = make(tr("Smooth"), QStringLiteral("actions/curve"), true);
    m_actLinear = make(tr("Linear"), QStringLiteral("actions/linear"), true);
    m_actConstant = make(tr("Stop-motion"), QStringLiteral("actions/constant"), true);
    m_actEaseIn = make(tr("Ease In"), QStringLiteral("actions/ease"));
    m_actEaseOut = make(tr("Ease Out"), QStringLiteral("actions/ease"));
    m_actEaseInOut = make(tr("Ease In-Out"), QStringLiteral("actions/ease"));
    m_actEaseLinear = make(tr("Linear (no ease)"), QStringLiteral("actions/linear"));
    m_actBounce = make(tr("Bounce"), QStringLiteral("actions/ease"));
    m_actElastic = make(tr("Elastic"), QStringLiteral("actions/ease"));
    m_actAuto = make(tr("Auto Tangents"), QStringLiteral("actions/ease"));
    m_actFlatten = make(tr("Flatten Tangents"), QStringLiteral("actions/linear"));
    m_actFrameAll = make(tr("Frame All"), QStringLiteral("actions/fit"));
    m_actDelete = make(tr("Delete Keys"), QStringLiteral("actions/delete"));
    m_actFrameAll->setShortcutContext(Qt::WidgetWithChildrenShortcut);

    connect(m_actSmooth, &QAction::triggered, this, [this] { setInterpolation(Interpolation::Smooth); });
    connect(m_actLinear, &QAction::triggered, this, [this] { setInterpolation(Interpolation::Linear); });
    connect(m_actConstant, &QAction::triggered, this,
        [this] { setInterpolation(Interpolation::Constant); });
    connect(m_actEaseIn, &QAction::triggered, this, [this] { applyEasePreset(EasePreset::EaseIn); });
    connect(m_actEaseOut, &QAction::triggered, this, [this] { applyEasePreset(EasePreset::EaseOut); });
    connect(m_actEaseInOut, &QAction::triggered, this,
        [this] { applyEasePreset(EasePreset::EaseInOut); });
    connect(m_actEaseLinear, &QAction::triggered, this,
        [this] { applyEasePreset(EasePreset::Linear); });
    connect(m_actBounce, &QAction::triggered, this,
        [this] { applyEasePreset(EasePreset::Bounce); });
    connect(m_actElastic, &QAction::triggered, this,
        [this] { applyEasePreset(EasePreset::Elastic); });
    connect(m_actAuto, &QAction::triggered, this, [this] { setAutoTangents(); });
    connect(m_actFlatten, &QAction::triggered, this, [this] { flattenTangents(); });
    connect(m_actFrameAll, &QAction::triggered, this, [this] { frameAll(); });
    connect(m_actDelete, &QAction::triggered, this, [this] { deleteSelectedKeys(); });

    m_toolbar->addAction(m_actSmooth);
    m_toolbar->addAction(m_actLinear);
    m_toolbar->addAction(m_actConstant);
    m_toolbar->addSeparator();
    auto *easeMenu = new QMenu(this);
    easeMenu->addAction(m_actEaseIn);
    easeMenu->addAction(m_actEaseOut);
    easeMenu->addAction(m_actEaseInOut);
    easeMenu->addAction(m_actEaseLinear);
    easeMenu->addSeparator();
    easeMenu->addAction(m_actBounce);
    easeMenu->addAction(m_actElastic);
    auto *easeButton = new QToolButton(m_toolbar);
    easeButton->setText(tr("Ease"));
    easeButton->setToolTip(tr("Ease presets for the selected keys"));
    easeButton->setMenu(easeMenu);
    easeButton->setPopupMode(QToolButton::InstantPopup);
    easeButton->setObjectName(QStringLiteral("easeButton"));
    m_toolbar->addWidget(easeButton);
    m_toolbar->addAction(m_actAuto);
    m_toolbar->addAction(m_actFlatten);
    m_toolbar->addSeparator();
    m_toolbar->addAction(m_actFrameAll);
    m_toolbar->addAction(m_actDelete);
    m_toolbar->addSeparator();
    auto *frameLabel = new QLabel(tr("Frame"), m_toolbar);
    frameLabel->setContentsMargins(6, 0, 4, 0);
    m_toolbar->addWidget(frameLabel);
    m_frameSpin = new QSpinBox(m_toolbar);
    m_frameSpin->setRange(1, 99999);
    m_frameSpin->setKeyboardTracking(false);
    m_frameSpin->setEnabled(false);
    m_frameSpin->setToolTip(tr("Frame of the selected key"));
    m_toolbar->addWidget(m_frameSpin);
    auto *valueLabel = new QLabel(tr("Value"), m_toolbar);
    valueLabel->setContentsMargins(8, 0, 4, 0);
    m_toolbar->addWidget(valueLabel);
    m_valueSpin = new QDoubleSpinBox(m_toolbar);
    m_valueSpin->setRange(-1e7, 1e7);
    m_valueSpin->setDecimals(3);
    m_valueSpin->setKeyboardTracking(false);
    m_valueSpin->setEnabled(false);
    m_valueSpin->setToolTip(tr("Value of the selected key"));
    m_toolbar->addWidget(m_valueSpin);

    connect(m_frameSpin, &QSpinBox::editingFinished, this, [this] {
        if (!m_updating)
            setSelectedKeyFrame(m_frameSpin->value() - 1);
        updateActions();
    });
    connect(m_valueSpin, &QDoubleSpinBox::valueChanged, this, [this](double v) {
        if (!m_updating)
            setSelectedKeyValue(v, nextDragKey());
    });

    connect(m_tree, &QTreeWidget::itemChanged, this, &FunctionCurvesPanel::onItemChanged);
    connect(m_tree, &QTreeWidget::currentItemChanged, this,
        [this](QTreeWidgetItem *, QTreeWidgetItem *) { onCurrentItemChanged(); });

    if (m_doc) {
        connect(m_doc, &Document::layerChanged, this, [this] { refresh(); });
        connect(m_doc, &Document::layersChanged, this, [this] { refresh(); });
        connect(m_doc, &Document::cameraChanged, this, [this] { refresh(); });
        connect(m_doc, &Document::currentLayerChanged, this, [this] { refresh(); });
        connect(m_doc, &Document::sceneSettingsChanged, this, [this] { refresh(); });
        connect(m_doc, &Document::documentReset, this, [this] {
            m_layerUid = ~Uid(0);
            refresh();
            m_graph->requestFit();
        });
        connect(m_doc, &Document::currentFrameChanged, m_graph, qOverload<>(&QWidget::update));
    }
    connect(ThemeNotifier::instance(), &ThemeNotifier::themeChanged, this,
        &FunctionCurvesPanel::onThemeChanged);

    m_layerUid = ~Uid(0);
    refresh();
    onThemeChanged();
}

void FunctionCurvesPanel::onThemeChanged()
{
    for (QAction *a : { m_actSmooth, m_actLinear, m_actConstant, m_actEaseIn, m_actEaseOut,
             m_actEaseInOut, m_actEaseLinear, m_actBounce, m_actElastic, m_actAuto, m_actFlatten, m_actFrameAll,
             m_actDelete })
        a->setIcon(icon(a->property("iconName").toString()));
    // Actions without an icon on the toolbar show their text.
    for (QAction *a : m_toolbar->actions()) {
        QWidget *w = m_toolbar->widgetForAction(a);
        if (auto *tb = qobject_cast<QToolButton *>(w))
            tb->setToolButtonStyle(
                a->icon().isNull() ? Qt::ToolButtonTextOnly : Qt::ToolButtonIconOnly);
    }
    m_graph->update();
}

QVector<int> FunctionCurvesPanel::listedChannels() const
{
    QVector<int> ids;
    if (hasLayer())
        for (int i = 0; i < kChannelCount; ++i)
            ids.push_back(i);
    if (hasLayer()) {
        const auto &rig = m_doc->layer(m_layerUid)->rig;
        if (rig)
            for (int i = 0; i < rig->joints.size(); ++i)
                ids.push_back(kRigBase + i);
    }
    for (int i = 0; i < cameraChannels().size(); ++i)
        ids.push_back(kCameraBase + i);
    return ids;
}

bool FunctionCurvesPanel::hasLayer() const
{
    return m_doc && m_layerUid != 0 && m_layerUid != ~Uid(0) && m_doc->layer(m_layerUid);
}

LayerTransform *FunctionCurvesPanel::transformFor(int id) const
{
    if (!m_doc)
        return nullptr;
    if (isCameraChannel(id))
        return &m_doc->scene().camera;
    if (id < 0 || id >= kChannelCount || !hasLayer())
        return nullptr;
    Layer *l = m_doc->layer(m_layerUid);
    return l ? &l->transform : nullptr;
}

const AnimatedValue *FunctionCurvesPanel::animatedValue(int id) const
{
    if (id >= kRigBase && hasLayer()) {
        const auto &rig = m_doc->layer(m_layerUid)->rig;
        const int i = id - kRigBase;
        return rig && i < rig->joints.size() ? &rig->joints[i].keys.channel(Channel::Rotation) : nullptr;
    }
    LayerTransform *t = transformFor(id);
    return t ? &t->channel(channelOf(id)) : nullptr;
}

bool FunctionCurvesPanel::canEdit(int id) const
{
    if (!animatedValue(id))
        return false;
    if (isCameraChannel(id))
        return true;
    Layer *l = m_doc->layer(m_layerUid);
    return l && !l->isEffectivelyLocked();
}

bool FunctionCurvesPanel::edit(int id, const QString &text,
    const std::function<void(LayerTransform &)> &fn, const QString &mergeKey)
{
    if (!canEdit(id))
        return false;
    if (id >= kRigBase) {
        Rig r = *m_doc->layer(m_layerUid)->rig;
        fn(r.joints[id - kRigBase].keys);
        m_doc->setRig(m_layerUid, r, text, mergeKey);
    } else if (isCameraChannel(id))
        m_doc->modifyCamera(text, fn, mergeKey);
    else
        m_doc->modifyTransform(m_layerUid, text, fn, mergeKey);
    return true;
}

bool FunctionCurvesPanel::selectionIsCamera() const
{
    return !m_selection.empty() && isCameraChannel(m_selection.begin()->channel);
}

QString FunctionCurvesPanel::nextDragKey()
{
    return QStringLiteral("fc-edit-%1").arg(++m_dragCounter);
}

// --- Channels ----------------------------------------------------------------

void FunctionCurvesPanel::setChannelVisible(int id, bool visible)
{
    if (visible)
        m_visible.insert(id);
    else
        m_visible.remove(id);
    if (auto *item = m_items.value(id)) {
        m_updating = true;
        item->setCheckState(0, visible ? Qt::Checked : Qt::Unchecked);
        m_updating = false;
    }
    m_graph->update();
}

QVector<int> FunctionCurvesPanel::visibleChannels() const
{
    QVector<int> ids;
    for (int id : listedChannels())
        if (m_visible.contains(id))
            ids.push_back(id);
    return ids;
}

void FunctionCurvesPanel::setFocusChannel(int id)
{
    if (m_focus == id)
        return;
    m_focus = id;
    if (auto *item = m_items.value(id)) {
        m_updating = true;
        m_tree->setCurrentItem(item);
        m_updating = false;
    }
    m_graph->update();
}

void FunctionCurvesPanel::onItemChanged(QTreeWidgetItem *item)
{
    if (m_updating)
        return;
    bool ok = false;
    const int id = item->data(0, kIdRole).toInt(&ok);
    if (!ok)
        return;
    if (item->checkState(0) == Qt::Checked)
        m_visible.insert(id);
    else
        m_visible.remove(id);
    m_graph->update();
}

void FunctionCurvesPanel::onCurrentItemChanged()
{
    if (m_updating)
        return;
    QTreeWidgetItem *item = m_tree->currentItem();
    bool ok = false;
    const int id = item ? item->data(0, kIdRole).toInt(&ok) : -1;
    if (!ok) {
        m_focus = -1;
    } else {
        m_focus = id;
        if (!m_visible.contains(id))
            setChannelVisible(id, true);
    }
    m_graph->update();
}

void FunctionCurvesPanel::rebuildList()
{
    m_updating = true;
    m_tree->clear();
    m_items.clear();
    m_knownAnimated.clear();
    const QVector<int> ids = listedChannels();

    auto addGroup = [this](const QString &title) {
        auto *g = new QTreeWidgetItem(m_tree);
        g->setText(0, title);
        g->setFlags(Qt::ItemIsEnabled);
        QFont f = g->font(0);
        f.setBold(true);
        g->setFont(0, f);
        g->setForeground(0, Theme::colors().textDim);
        g->setExpanded(true);
        return g;
    };
    QTreeWidgetItem *layerGroup = nullptr, *cameraGroup = nullptr;
    for (int id : ids) {
        QTreeWidgetItem *parent;
        if (isCameraChannel(id)) {
            if (!cameraGroup)
                cameraGroup = addGroup(tr("Camera"));
            parent = cameraGroup;
        } else {
            if (!layerGroup) {
                Layer *l = m_doc->layer(m_layerUid);
                layerGroup = addGroup(l ? l->name : tr("Layer"));
                layerGroup->setData(0, kIdRole + 1, QStringLiteral("layer"));
            }
            parent = layerGroup;
        }
        auto *item = new QTreeWidgetItem(parent);
        item->setText(0, id >= kRigBase ? m_doc->layer(m_layerUid)->rig->joints[id - kRigBase].name
                                           : channelLabel(id));
        item->setData(0, kIdRole, id);
        item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable);
        QPixmap sw(10, 10);
        sw.fill(Qt::transparent);
        {
            QPainter p(&sw);
            p.setRenderHint(QPainter::Antialiasing);
            p.setPen(Qt::NoPen);
            p.setBrush(channelColor(id));
            p.drawRoundedRect(QRectF(0.5, 0.5, 9, 9), 2, 2);
        }
        item->setIcon(0, QIcon(sw));
        m_items.insert(id, item);
        const AnimatedValue *av = animatedValue(id);
        if (av && av->isAnimated()) {
            m_visible.insert(id);
            m_knownAnimated.insert(id);
        }
        item->setCheckState(0, m_visible.contains(id) ? Qt::Checked : Qt::Unchecked);
    }
    m_tree->expandAll();
    m_updating = false;
    updateList();
}

void FunctionCurvesPanel::updateList()
{
    m_updating = true;
    for (auto it = m_items.cbegin(); it != m_items.cend(); ++it) {
        const int id = it.key();
        QTreeWidgetItem *item = it.value();
        if (id >= kRigBase && animatedValue(id))
            item->setText(0, m_doc->layer(m_layerUid)->rig->joints[id - kRigBase].name);
        const AnimatedValue *av = animatedValue(id);
        const bool animated = av && av->isAnimated();
        if (animated && !m_knownAnimated.contains(id)) {
            m_knownAnimated.insert(id);
            m_visible.insert(id);
        } else if (!animated) {
            m_knownAnimated.remove(id);
        }
        item->setCheckState(0, m_visible.contains(id) ? Qt::Checked : Qt::Unchecked);
        item->setText(1, animated ? QStringLiteral("◆") : QString());
        item->setForeground(1, Theme::colors().keyframe);
        QFont f = item->font(0);
        f.setBold(animated);
        item->setFont(0, f);
        item->setToolTip(0, animated ? tr("Animated: %1 keys").arg(av->keys().size()) : tr("Not animated"));
    }
    // Layer group title follows renames.
    if (Layer *l = m_doc ? m_doc->layer(m_layerUid) : nullptr) {
        for (int i = 0; i < m_tree->topLevelItemCount(); ++i) {
            QTreeWidgetItem *g = m_tree->topLevelItem(i);
            if (g->data(0, kIdRole + 1).toString() == QLatin1String("layer"))
                g->setText(0, l->name);
        }
    }
    m_updating = false;
}

void FunctionCurvesPanel::refresh()
{
    if (!m_doc)
        return;
    Layer *curLayer = m_doc->currentLayer();
    const Uid cur = curLayer ? curLayer->uid : 0;
    if (cur != m_layerUid || listedChannels().size() != m_items.size()) {
        m_layerUid = cur;
        m_selection.clear();
        m_visible.clear();
        m_focus = -1;
        rebuildList();
        m_graph->requestFit();
    } else {
        updateList();
    }
    // Drop selected keys that no longer exist (undo, deletion).
    for (auto it = m_selection.begin(); it != m_selection.end();) {
        const AnimatedValue *av = animatedValue(it->channel);
        if (!av || !av->hasKey(it->frame))
            it = m_selection.erase(it);
        else
            ++it;
    }
    updateActions();
    m_graph->update();
}

void FunctionCurvesPanel::updateActions()
{
    const bool has = !m_selection.empty();
    const bool editable = has && canEdit(m_selection.begin()->channel);
    for (QAction *a : { m_actSmooth, m_actLinear, m_actConstant, m_actEaseIn, m_actEaseOut,
             m_actEaseInOut, m_actEaseLinear, m_actBounce, m_actElastic, m_actAuto, m_actFlatten,
             m_actDelete })
        a->setEnabled(editable);
    m_actFrameAll->setEnabled(true);

    bool allSmooth = has, allLinear = has, allConst = has;
    for (const KeyId &k : m_selection) {
        const AnimatedValue *av = animatedValue(k.channel);
        const Keyframe *kf = av ? av->key(k.frame) : nullptr;
        if (!kf) {
            allSmooth = allLinear = allConst = false;
            break;
        }
        allSmooth = allSmooth && kf->interp == Interpolation::Smooth;
        allLinear = allLinear && kf->interp == Interpolation::Linear;
        allConst = allConst && kf->interp == Interpolation::Constant;
    }
    m_actSmooth->setChecked(allSmooth);
    m_actLinear->setChecked(allLinear);
    m_actConstant->setChecked(allConst);

    m_updating = true;
    const bool single = m_selection.size() == 1 && editable;
    m_frameSpin->setEnabled(single);
    m_valueSpin->setEnabled(single);
    if (single) {
        const KeyId k = *m_selection.begin();
        const Keyframe *kf = animatedValue(k.channel)->key(k.frame);
        if (kf) {
            m_frameSpin->setValue(k.frame + 1);
            m_valueSpin->setValue(kf->value);
        }
    }
    m_updating = false;
}

// --- Selection -----------------------------------------------------------------

QVector<KeyId> FunctionCurvesPanel::selectedKeys() const
{
    return QVector<KeyId>(m_selection.begin(), m_selection.end());
}

void FunctionCurvesPanel::clearSelection()
{
    if (m_selection.empty())
        return;
    m_selection.clear();
    updateActions();
    m_graph->update();
}

void FunctionCurvesPanel::selectKey(const KeyId &key, bool add)
{
    selectKeys({ key }, add);
}

void FunctionCurvesPanel::selectKeys(const QVector<KeyId> &keys, bool add)
{
    bool camera = !keys.isEmpty() && isCameraChannel(keys.first().channel);
    if (add && !m_selection.empty() && selectionIsCamera() != camera && !keys.isEmpty())
        add = false; // Never mix layer and camera keys
    // Each joint owns a separate set of curves and a separate undo target.
    if (add && !m_selection.empty() && !keys.isEmpty()
        && std::max(m_selection.begin()->channel, keys.first().channel) >= kRigBase
        && m_selection.begin()->channel != keys.first().channel)
        add = false;
    if (!add)
        m_selection.clear();
    for (const KeyId &k : keys) {
        if (std::max(k.channel, keys.first().channel) >= kRigBase && k.channel != keys.first().channel)
            continue;
        if (isCameraChannel(k.channel) != camera && !m_selection.empty())
            continue;
        const AnimatedValue *av = animatedValue(k.channel);
        if (av && av->hasKey(k.frame))
            m_selection.insert(k);
    }
    updateActions();
    m_graph->update();
}

// --- Editing ---------------------------------------------------------------------

int FunctionCurvesPanel::moveKeys(int deltaFrames, double deltaValue, const QString &mergeKey)
{
    if (m_selection.empty() || !canEdit(m_selection.begin()->channel))
        return 0;
    int d = deltaFrames;
    auto valid = [&](int delta) {
        for (const KeyId &k : m_selection) {
            const AnimatedValue *av = animatedValue(k.channel);
            if (!av)
                return false;
            const int nf = k.frame + delta;
            if (nf < 0)
                return false;
            if (av->hasKey(nf) && m_selection.count({ k.channel, nf }) == 0)
                return false;
        }
        return true;
    };
    while (d != 0 && !valid(d))
        d += d > 0 ? -1 : 1;
    if (d == 0 && deltaValue == 0.0)
        return 0;

    std::vector<KeyId> order(m_selection.begin(), m_selection.end());
    if (d > 0)
        std::reverse(order.begin(), order.end()); // Move the furthest key first
    std::set<KeyId> moved;
    for (const KeyId &k : m_selection)
        moved.insert({ k.channel, k.frame + d });
    const int anyChannel = m_selection.begin()->channel;
    m_selection = moved; // Before editing: the refresh triggered by the edit prunes by frame
    edit(anyChannel, tr("Move Keyframes"),
        [&](LayerTransform &t) {
            for (const KeyId &k : order) {
                AnimatedValue &av = chan(t, k.channel);
                int frame = k.frame;
                if (d != 0) {
                    av.moveKey(frame, frame + d);
                    frame += d;
                }
                if (deltaValue != 0.0) {
                    if (const Keyframe *kp = av.key(frame)) {
                        Keyframe nk = *kp;
                        nk.value += deltaValue;
                        av.setKey(nk);
                    }
                }
            }
        },
        mergeKey);
    updateActions();
    return d;
}

bool FunctionCurvesPanel::addKey(int id, int frame)
{
    const AnimatedValue *av = animatedValue(id);
    if (!av || frame < 0 || av->hasKey(frame) || !canEdit(id))
        return false;
    const double value = av->valueAt(frame);
    edit(id, tr("Add Keyframe"), [&](LayerTransform &t) { chan(t, id).setKey(frame, value); }, {});
    m_visible.insert(id);
    selectKey({ id, frame }, false);
    setChannelVisible(id, true);
    return true;
}

int FunctionCurvesPanel::deleteSelectedKeys()
{
    if (m_selection.empty() || !canEdit(m_selection.begin()->channel))
        return 0;
    const std::vector<KeyId> keys(m_selection.begin(), m_selection.end());
    m_selection.clear();
    edit(keys.front().channel, tr("Delete Keyframes"),
        [&](LayerTransform &t) {
            for (const KeyId &k : keys)
                chan(t, k.channel).removeKey(k.frame);
        },
        {});
    updateActions();
    return int(keys.size());
}

void FunctionCurvesPanel::setInterpolation(Interpolation interp)
{
    if (m_selection.empty() || !canEdit(m_selection.begin()->channel))
        return;
    const std::vector<KeyId> keys(m_selection.begin(), m_selection.end());
    edit(keys.front().channel, tr("Set Interpolation"),
        [&](LayerTransform &t) {
            for (const KeyId &k : keys)
                chan(t, k.channel).setInterpolation(k.frame, interp);
        },
        {});
}

void FunctionCurvesPanel::setStep(int step)
{
    QVector<int> ids;
    for (const KeyId &k : m_selection)
        if (!ids.contains(k.channel))
            ids << k.channel;
    if (ids.isEmpty())
        for (int id : visibleChannels())
            ids << id;
    if (ids.isEmpty() || !canEdit(ids.first()))
        return;
    edit(ids.first(), tr("Set Key Step"),
        [&](LayerTransform &t) {
            for (int id : ids)
                if (id == ids.first() || (id < kRigBase && ids.first() < kRigBase))
                    chan(t, id).setStep(step);
        },
        {});
    updateActions();
}

void FunctionCurvesPanel::setAutoTangents()
{
    if (m_selection.empty() || !canEdit(m_selection.begin()->channel))
        return;
    const std::vector<KeyId> keys(m_selection.begin(), m_selection.end());
    edit(keys.front().channel, tr("Auto Tangents"),
        [&](LayerTransform &t) {
            for (const KeyId &k : keys) {
                AnimatedValue &av = chan(t, k.channel);
                if (const Keyframe *kp = av.key(k.frame)) {
                    Keyframe nk = *kp;
                    nk.autoTangents = true;
                    av.setKey(nk);
                }
            }
        },
        {});
}

void FunctionCurvesPanel::flattenTangents()
{
    if (m_selection.empty() || !canEdit(m_selection.begin()->channel))
        return;
    const std::vector<KeyId> keys(m_selection.begin(), m_selection.end());
    edit(keys.front().channel, tr("Flatten Tangents"),
        [&](LayerTransform &t) {
            for (const KeyId &k : keys) {
                AnimatedValue &av = chan(t, k.channel);
                if (const Keyframe *kp = av.key(k.frame)) {
                    Keyframe nk = *kp;
                    nk.inHandle.setY(0);
                    nk.outHandle.setY(0);
                    nk.autoTangents = false;
                    av.setKey(nk);
                }
            }
        },
        {});
}

void FunctionCurvesPanel::applyEasePreset(EasePreset preset)
{
    switch (preset) {
    case EasePreset::EaseIn:
        applyEase(-1, kEasePresetPercent);
        break;
    case EasePreset::EaseOut:
        applyEase(kEasePresetPercent, -1);
        break;
    case EasePreset::EaseInOut:
        applyEase(kEasePresetPercent, kEasePresetPercent);
        break;
    case EasePreset::Bounce:
    case EasePreset::Elastic: {
        if (m_selection.empty() || !canEdit(m_selection.begin()->channel))
            return;
        const std::vector<KeyId> keys(m_selection.begin(), m_selection.end());
        const auto shape
            = preset == EasePreset::Bounce ? ease::Shape::Bounce : ease::Shape::Elastic;
        edit(keys.front().channel, preset == EasePreset::Bounce ? tr("Bounce") : tr("Elastic"),
            [&](LayerTransform &t) {
                // Backwards, so that new keys do not become the next key of one before.
                for (auto it = keys.rbegin(); it != keys.rend(); ++it) {
                    AnimatedValue &av = chan(t, it->channel);
                    const int next = av.nextKeyFrame(it->frame);
                    const Keyframe *a = av.key(it->frame);
                    const Keyframe *b = next >= 0 ? av.key(next) : nullptr;
                    if (!a || !b)
                        continue;
                    for (const Keyframe &k : ease::keys(*a, *b, shape))
                        av.setKey(k);
                }
            },
            {});
        break;
    }
    case EasePreset::Linear: {
        if (m_selection.empty() || !canEdit(m_selection.begin()->channel))
            return;
        const std::vector<KeyId> keys(m_selection.begin(), m_selection.end());
        edit(keys.front().channel, tr("Linear Ease"),
            [&](LayerTransform &t) {
                for (const KeyId &k : keys)
                    chordKey(chan(t, k.channel), k.frame);
            },
            {});
        break;
    }
    }
}

void FunctionCurvesPanel::applyEase(double outPercent, double inPercent)
{
    if (m_selection.empty() || !canEdit(m_selection.begin()->channel))
        return;
    const std::vector<KeyId> keys(m_selection.begin(), m_selection.end());
    edit(keys.front().channel, tr("Set Ease"),
        [&](LayerTransform &t) {
            for (const KeyId &k : keys)
                easeKey(chan(t, k.channel), k.frame, outPercent, inPercent);
        },
        {});
}

bool FunctionCurvesPanel::setHandle(const KeyId &key, bool outHandle, const QPointF &handle,
    bool breakSymmetry, const QString &mergeKey)
{
    const AnimatedValue *av = animatedValue(key.channel);
    const Keyframe *kp = av ? av->key(key.frame) : nullptr;
    if (!kp || !canEdit(key.channel))
        return false;
    const int prev = av->previousKeyFrame(key.frame);
    const int next = av->nextKeyFrame(key.frame);
    if (outHandle ? next < 0 : prev < 0)
        return false;
    const double span = outHandle ? next - key.frame : key.frame - prev;
    QPointF h = handle;
    h.setX(outHandle ? std::clamp(h.x(), 0.0, span) : std::clamp(h.x(), -span, 0.0));
    const bool hasOpp = outHandle ? prev >= 0 : next >= 0;
    const double oppSpan = outHandle ? key.frame - prev : next - key.frame;

    edit(key.channel, tr("Edit Tangent"),
        [&](LayerTransform &t) {
            AnimatedValue &a = chan(t, key.channel);
            const Keyframe *cur = a.key(key.frame);
            if (!cur)
                return;
            Keyframe k = *cur;
            QPointF &mine = outHandle ? k.outHandle : k.inHandle;
            QPointF &opp = outHandle ? k.inHandle : k.outHandle;
            mine = h;
            if (!breakSymmetry && hasOpp) {
                const double len = std::hypot(h.x(), h.y());
                const double oppLen = std::hypot(opp.x(), opp.y());
                if (len > 1e-9 && oppLen > 1e-9) {
                    QPointF o(-h.x() / len * oppLen, -h.y() / len * oppLen);
                    if (std::abs(o.x()) > oppSpan && std::abs(o.x()) > 1e-9)
                        o *= oppSpan / std::abs(o.x());
                    opp = o;
                }
            }
            k.autoTangents = false;
            a.setKey(k);
        },
        mergeKey);
    return true;
}

bool FunctionCurvesPanel::setSelectedKeyFrame(int frame)
{
    if (m_selection.size() != 1)
        return false;
    const KeyId k = *m_selection.begin();
    if (frame == k.frame)
        return true;
    moveKeys(frame - k.frame, 0.0);
    return m_selection.begin()->frame == frame;
}

bool FunctionCurvesPanel::setSelectedKeyValue(double value, const QString &mergeKey)
{
    if (m_selection.size() != 1)
        return false;
    const KeyId k = *m_selection.begin();
    const AnimatedValue *av = animatedValue(k.channel);
    const Keyframe *kf = av ? av->key(k.frame) : nullptr;
    if (!kf)
        return false;
    const double delta = value - kf->value;
    if (delta == 0.0)
        return true;
    moveKeys(0, delta, mergeKey);
    return true;
}

int FunctionCurvesPanel::applyEaseToRange(
    Document *doc, Uid layer, int fromFrame, int toFrame, double outPercent, double inPercent)
{
    Layer *l = doc ? doc->layer(layer) : nullptr;
    if (!l)
        return 0;
    if (toFrame < fromFrame)
        std::swap(fromFrame, toFrame);
    int count = 0;
    for (int i = 0; i < kChannelCount; ++i)
        for (auto it = l->transform.channels[i].keys().cbegin();
             it != l->transform.channels[i].keys().cend(); ++it)
            if (it.key() >= fromFrame && it.key() <= toFrame)
                ++count;
    if (count == 0)
        return 0;
    doc->modifyTransform(layer, QCoreApplication::translate("wp::FunctionCurvesPanel", "Set Ease"),
        [&](LayerTransform &t) {
            for (int i = 0; i < kChannelCount; ++i) {
                AnimatedValue &av = t.channels[i];
                QList<int> frames;
                for (auto it = av.keys().cbegin(); it != av.keys().cend(); ++it)
                    if (it.key() >= fromFrame && it.key() <= toFrame)
                        frames.push_back(it.key());
                for (int f : frames)
                    easeKey(av, f, outPercent, inPercent);
            }
        });
    return count;
}

void FunctionCurvesPanel::frameAll()
{
    m_graph->frameAll();
}

WP_REGISTER_PANEL({ "functions", QT_TRANSLATE_NOOP("wp::Panels", "Function Curves"),
    Qt::BottomDockWidgetArea, false, 30, "bottom",
    [](const AppContext &ctx, QWidget *parent) -> QWidget * {
        return new FunctionCurvesPanel(ctx, parent);
    } })

} // namespace wp

#include "FunctionCurvesPanel.moc"
