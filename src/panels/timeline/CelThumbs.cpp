#include "panels/timeline/CelThumbs.h"

#include "canvas/CanvasView.h"
#include "core/Document.h"
#include "panels/layers/InstanceThumbnail.h"
#include "render/Renderer.h"
#include "render/ThumbnailSource.h"

#include <memory>

#include <QElapsedTimer>
#include <QGuiApplication>

#include <algorithm>

namespace wp {

namespace {
    constexpr int kMostEntries = 6000;
    constexpr int kSliceMs = 6;
    constexpr int kIntervalMs = 12; // Leaves most of the time to drawing and playback
}

CelThumbs::CelThumbs(Document *doc, QObject *parent)
    : QObject(parent)
    , m_doc(doc)
{
    m_timer.setInterval(kIntervalMs);
    connect(&m_timer, &QTimer::timeout, this, &CelThumbs::work);
    if (!doc)
        return;
    connect(doc, &Document::drawingChanged, this, [this](Uid layer, const QString &name) {
        for (auto it = m_entries.begin(); it != m_entries.end(); ++it)
            if (it.key().layer == layer && it.key().drawing == name)
                it->stale = true;
    });
    auto all = [this]() {
        for (Entry &e : m_entries)
            e.stale = true;
    };
    connect(doc, &Document::layerChanged, this, [this](Uid uid) {
        const auto *parent = m_doc->layer(uid);
        for (auto it = m_entries.begin(); it != m_entries.end(); ++it)
            if (it.key().layer == uid || (parent && std::any_of(parent->children.begin(),
                    parent->children.end(), [&](const auto &c) { return it.key().layer == c->uid; })))
                it->stale = true;
    });
    connect(doc, &Document::paletteChanged, this, all);
    connect(doc, &Document::documentReset, this, [this]() {
        m_entries.clear();
        m_queue.clear();
    });
}

QPixmap CelThumbs::get(const Layer *layer, const QString &asked, const QSize &size, int frame)
{
    // An instance of a symbol has no drawing; its picture is the symbol's.
    const QString drawing = layer && layer->type == LayerType::Instance && m_doc
        ? thumbnailName(m_doc->scene(), *layer, m_doc->currentFrame())
        : asked;
    if (!layer || drawing.isEmpty() || size.isEmpty())
        return {};
    const bool rigged = layer->rig || (layer->parent && layer->parent->rig);
    if (frame < 0 && m_doc)
        frame = m_doc->currentFrame();
    const Key key { layer->uid, drawing, rigged ? frame : -1 };
    Entry &e = m_entries[key];
    if (e.stale || e.size != size) {
        e.size = size;
        const int at = int(m_queue.indexOf(key));
        if (at >= 0)
            m_queue.removeAt(at);
        m_queue.push_back(key);
        if (!m_timer.isActive())
            m_timer.start();
    }
    return e.pixmap;
}

void CelThumbs::work()
{
    if (!m_doc || m_queue.isEmpty()) {
        m_timer.stop();
        return;
    }
    if (m_rendering || CanvasView::anyBusy())
        return; // The hand comes first; the next tick looks again
    QElapsedTimer clock;
    clock.start();
    while (!m_queue.isEmpty() && clock.elapsed() < kSliceMs) {
        const Key key = m_queue.takeLast();
        const auto it = m_entries.find(key);
        const Layer *l = m_doc->scene().findLayer(key.layer);
        const Drawing *d = l ? l->findDrawing(key.drawing) : nullptr;
        if (it == m_entries.end())
            continue;
        const bool instance = l && l->type == LayerType::Instance;
        if (!d && !instance) {
            m_entries.erase(it);
            continue;
        }
        const double dpr = std::max(1.0, qGuiApp->devicePixelRatio());
        if (key.frame >= 0) {
            const auto job = std::make_shared<ThumbnailSource>(*l, *d, m_doc->scene().palettes);
            m_rendering = true;
            it->stale = false;
            it->ticket = ++m_ticket;
            m_pool.start([this, job, key, dpr, size = it->size, ticket = it->ticket] {
                auto image = Renderer::renderThumbnail(job->layer, job->drawing, job->palettes,
                    size * dpr, QColor(250, 250, 249), key.frame);
                image.setDevicePixelRatio(dpr);
                QMetaObject::invokeMethod(this, [this, key, size, ticket, image] {
                    m_rendering = false;
                    auto entry = m_entries.find(key);
                    if (entry == m_entries.end() || entry->stale || entry->ticket != ticket
                        || entry->size != size)
                        return;
                    entry->pixmap = QPixmap::fromImage(image);
                    ++m_drawn;
                    emit ready(key.layer);
                }, Qt::QueuedConnection);
            });
            return;
        }
        QImage img = instance
            ? instanceThumbnail(m_doc->scene(), *l, m_doc->currentFrame(), it->size * dpr,
                  QColor(250, 250, 249))
            : Renderer::renderThumbnail(
                  *l, *d, m_doc->scene().palettes, it->size * dpr, QColor(250, 250, 249));
        img.setDevicePixelRatio(dpr);
        it->pixmap = QPixmap::fromImage(img);
        it->stale = false;
        ++m_drawn;
        emit ready(key.layer);
    }
    // Closed scenes empty the store; a very long one starts over.
    if (m_entries.size() > kMostEntries && m_queue.isEmpty())
        m_entries.clear();
}

} // namespace wp
