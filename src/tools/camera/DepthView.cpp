#include "tools/camera/DepthView.h"

#include "app/Theme.h"
#include "core/Document.h"
#include "core/Scene.h"
#include "widgets/kit/Kit.h"

#include <QMouseEvent>
#include <QPainter>

#include <algorithm>
#include <cmath>

namespace wp {

namespace {
    constexpr int kMaxRows = 14;
}

DepthView::DepthView(Document *doc, QWidget *parent)
    : QWidget(parent)
    , m_doc(doc)
{
    setToolTip(tr("Drag a mark to the right to put the layer farther away. The camera then "
                  "passes it more slowly. Double click puts it back."));
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    const auto refresh = [this] {
        updateGeometry();
        update();
    };
    connect(doc, &Document::layersChanged, this, refresh);
    connect(doc, &Document::layerChanged, this, refresh);
    connect(doc, &Document::documentReset, this, refresh);
    connect(doc, &Document::currentLayerChanged, this, refresh);
    connect(doc, &Document::currentFrameChanged, this, refresh);
}

QVector<Layer *> DepthView::rows() const
{
    QVector<Layer *> out;
    if (!m_doc)
        return out;
    for (const auto &child : m_doc->scene().root->children) {
        if (child->selectionStore)
            continue;
        out.push_back(child.get());
        if (out.size() == kMaxRows)
            break;
    }
    return out;
}

int DepthView::rowHeight() const
{
    return kit::px(22);
}

QSize DepthView::sizeHint() const
{
    return { kit::px(220), int(rows().size()) * rowHeight() + kit::px(18) };
}

QRectF DepthView::track() const
{
    const int names = std::min(kit::px(80), width() / 3);
    return QRectF(names + kit::px(6), 0, width() - names - kit::px(16), rows().size() * rowHeight());
}

// Where a mark stands follows how much the layer moves with the camera: twice
// as much at the left end, not at all at the right.
double DepthView::xOf(double depth) const
{
    const double f = camera::kFocalDistance / (camera::kFocalDistance + depth);
    const QRectF t = track();
    return t.left() + std::clamp(1 - f / 2, 0.0, 1.0) * t.width();
}

double DepthView::depthAt(double x) const
{
    const QRectF t = track();
    const double at = std::clamp((x - t.left()) / std::max(1.0, t.width()), 0.0, 0.95);
    const double depth = camera::kFocalDistance * (1 / (2 * (1 - at)) - 1);
    // The picture plane is easy to hit.
    return std::abs(x - xOf(0)) < kit::px(5) ? 0.0 : std::round(depth / 10) * 10;
}

QPointF DepthView::markOf(int row) const
{
    const QVector<Layer *> all = rows();
    if (row < 0 || row >= all.size())
        return {};
    const double z = all[row]->transform.channel(Channel::PosZ).valueAt(m_doc->currentFrame());
    return { xOf(z), (row + 0.5) * rowHeight() };
}

void DepthView::paintEvent(QPaintEvent *)
{
    if (!m_doc)
        return;
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QVector<Layer *> all = rows();
    const QRectF t = track();
    const QColor dim = palette().color(QPalette::Disabled, QPalette::Text);
    p.setPen(QPen(dim, 1, Qt::DashLine));
    p.drawLine(QPointF(xOf(0), 0), QPointF(xOf(0), t.bottom()));
    for (int row = 0; row < all.size(); ++row) {
        const double y = (row + 0.5) * rowHeight();
        const bool current = all[row]->uid == m_doc->currentLayerUid();
        p.setPen(current ? Theme::colors().accent : palette().color(QPalette::Text));
        const QRectF name(kit::px(4), y - rowHeight() / 2.0, t.left() - kit::px(8), rowHeight());
        p.drawText(name, Qt::AlignVCenter | Qt::AlignLeft,
            p.fontMetrics().elidedText(all[row]->name, Qt::ElideRight, int(name.width())));
        p.setPen(QPen(kit::track(), 2));
        p.drawLine(QPointF(t.left(), y), QPointF(t.right(), y));
        const QPointF mark = markOf(row);
        // A card standing upright, smaller the farther it is.
        const double z = all[row]->transform.channel(Channel::PosZ).valueAt(m_doc->currentFrame());
        const double f = camera::kFocalDistance / (camera::kFocalDistance + std::max(-500.0, z));
        const double h = std::clamp(rowHeight() * 0.62 * std::sqrt(f), 6.0, rowHeight() - 2.0);
        p.setPen(Qt::NoPen);
        p.setBrush(current ? Theme::colors().accent : palette().color(QPalette::Text));
        p.drawRoundedRect(QRectF(mark.x() - kit::px(3), y - h / 2, kit::px(6), h), 2, 2);
    }
    p.setPen(dim);
    const QRectF foot(t.left(), t.bottom(), t.width(), kit::px(18));
    p.drawText(foot, Qt::AlignLeft | Qt::AlignVCenter, tr("near"));
    p.drawText(foot, Qt::AlignRight | Qt::AlignVCenter, tr("far"));
}

void DepthView::setDepth(Uid uid, double depth)
{
    const Layer *layer = m_doc->layer(uid);
    if (!layer)
        return;
    const int frame = m_doc->currentFrame();
    if (layer->transform.channel(Channel::PosZ).valueAt(frame) == depth)
        return;
    m_doc->modifyTransform(
        uid, tr("Layer Depth"),
        [&](LayerTransform &t) {
            AnimatedValue &z = t.channel(Channel::PosZ);
            if (z.isAnimated())
                z.setKey(frame, depth);
            else
                z.setBaseValue(depth);
        },
        QStringLiteral("layer-depth-%1").arg(m_gesture));
}

void DepthView::mousePressEvent(QMouseEvent *event)
{
    const QVector<Layer *> all = rows();
    const int row = int(event->position().y()) / std::max(1, rowHeight());
    if (event->button() != Qt::LeftButton || row < 0 || row >= all.size())
        return;
    ++m_gesture;
    m_doc->setCurrentLayer(all[row]->uid);
    if (event->position().x() >= track().left() - kit::px(8)) {
        m_drag = all[row]->uid;
        setDepth(m_drag, depthAt(event->position().x()));
    }
}

void DepthView::mouseMoveEvent(QMouseEvent *event)
{
    if (m_drag)
        setDepth(m_drag, depthAt(event->position().x()));
}

void DepthView::mouseReleaseEvent(QMouseEvent *)
{
    m_drag = 0;
}

void DepthView::mouseDoubleClickEvent(QMouseEvent *event)
{
    const QVector<Layer *> all = rows();
    const int row = int(event->position().y()) / std::max(1, rowHeight());
    if (row >= 0 && row < all.size()) {
        ++m_gesture;
        setDepth(all[row]->uid, 0);
    }
}

} // namespace wp
