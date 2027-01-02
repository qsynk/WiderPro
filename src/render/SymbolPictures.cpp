#include "render/SymbolPictures.h"

#include "core/Symbols.h"

#include <QSet>

#include <cmath>

namespace wp {

namespace {

    constexpr int kSteps = 4; // Places within a pixel
    constexpr qsizetype kMostBytes = qsizetype(128) * 1024 * 1024;
    constexpr double kLargest = 2048;

    bool plainTree(const Scene &book, const Layer &layer, int depth)
    {
        if (!layer.visible)
            return true;
        const bool blends = layer.blend != BlendMode::Normal
            && !(layer.isContainer() && layer.blend == BlendMode::PassThrough);
        if (layer.rig || blends || layer.type == LayerType::Generator || layer.type == LayerType::Adjustment
            || layer.clipToBelow || layer.hasActiveMask() || !layer.shownEffects().isEmpty())
            return false;
        if (layer.type == LayerType::Instance) {
            const Scene *inner = symbols::find(book, layer.instance.symbol);
            return !inner || (depth < symbols::kMostNested && plainTree(book, *inner->root, depth + 1));
        }
        for (const auto &child : layer.children)
            if (!plainTree(book, *child, depth))
                return false;
        return true;
    }

} // namespace

bool SymbolPictures::worthIt(const Layer &parent)
{
    QSet<Uid> seen;
    for (const auto &child : parent.children) {
        if (child->type != LayerType::Instance || !child->visible)
            continue;
        if (seen.contains(child->instance.symbol))
            return true;
        seen.insert(child->instance.symbol);
    }
    return false;
}

bool SymbolPictures::paint(QPainter &p, const Scene &book, const Scene &symbol, int frame,
    const std::function<void(QPainter &)> &draw)
{
    auto known = m_symbols.constFind(&symbol);
    if (known == m_symbols.constEnd()) {
        Symbol s;
        s.plain = plainTree(book, *symbol.root, 0);
        if (s.plain)
            s.bounds = symbols::bounds(book, symbol);
        known = m_symbols.insert(&symbol, s);
    }
    if (!known->plain)
        return false;
    if (known->bounds.isEmpty())
        return true; // Nothing to draw

    const double dpr = p.device()->devicePixelRatioF();
    const QTransform t = p.transform() * QTransform::fromScale(dpr, dpr); // To device pixels
    if (!t.isAffine())
        return false;
    // The whole pixel and the quarter within it.
    const double qx = std::round(t.dx() * kSteps), qy = std::round(t.dy() * kSteps);
    const double wholeX = std::floor(qx / kSteps), wholeY = std::floor(qy / kSteps);
    const int subX = int(qx - wholeX * kSteps), subY = int(qy - wholeY * kSteps);
    const QTransform own(t.m11(), t.m12(), t.m21(), t.m22(), double(subX) / kSteps, double(subY) / kSteps);
    const QRectF area = own.mapRect(known->bounds).adjusted(-3, -3, 3, 3);
    if (area.width() > kLargest || area.height() > kLargest)
        return false;
    const QPoint corner(int(std::floor(area.left())), int(std::floor(area.top())));
    const Key key { &symbol, frame, std::llround(t.m11() * 1e6), std::llround(t.m12() * 1e6),
        std::llround(t.m21() * 1e6), std::llround(t.m22() * 1e6), subX, subY };
    auto it = m_pictures.constFind(key);
    if (it == m_pictures.constEnd()) {
        const QSize size(int(std::ceil(area.right())) - corner.x(), int(std::ceil(area.bottom())) - corner.y());
        if (m_bytes + qsizetype(size.width()) * size.height() * 4 > kMostBytes)
            return false;
        QImage img(size, QImage::Format_ARGB32_Premultiplied);
        if (img.isNull())
            return false;
        img.fill(Qt::transparent);
        {
            QPainter own_(&img);
            own_.setRenderHints(p.renderHints());
            own_.setTransform(own * QTransform::fromTranslate(-corner.x(), -corner.y()));
            draw(own_);
        }
        img.setDevicePixelRatio(dpr);
        m_bytes += img.sizeInBytes();
        it = m_pictures.insert(key, img);
    }
    p.save();
    p.resetTransform();
    p.drawImage(QPointF((wholeX + corner.x()) / dpr, (wholeY + corner.y()) / dpr), *it);
    p.restore();
    return true;
}

} // namespace wp
