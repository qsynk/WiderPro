#include "canvas/PagePictures.h"

#include "core/Document.h"
#include "core/Pages.h"
#include "core/Scene.h"
#include "render/Renderer.h"
#include "tools/inkpaint/FillOps.h"

#include <QCoreApplication>
#include <QPainter>
#include <QtConcurrent>

#include <algorithm>
#include <cmath>

namespace wp {

namespace {

    constexpr qsizetype kMostBytes = 160 * 1024 * 1024;
    constexpr double kMostPixels = 24e6; // Of one picture

    // Steps, so that zooming does not ask for a new picture all the time.
    double level(double scale, const Scene &scene)
    {
        const double most = std::sqrt(kMostPixels / std::max(1.0, double(scene.width) * scene.height));
        int half = -10; // Steps of a half power of two, exact at whole ones
        const auto at = [&half]() { return std::ldexp(half % 2 ? std::sqrt(0.5) : 1.0, (half + (half > 0 ? 1 : 0)) / 2); };
        while (at() < scale * 0.99 && half < 4)
            ++half;
        return std::min(at(), most);
    }

    // What a page shows at its first frame, with lines that run over its edge.
    QRectF extent(const Scene &scene)
    {
        const QRectF paper = scene.cameraMatrixAt(0).mapRect(scene.cameraRect());
        QRectF art = paper;
        for (const Layer *l : scene.drawingLayers()) {
            if (!l->isEffectivelyVisible())
                continue;
            if (const Drawing *d = l->drawingAt(l->sourceFrame(0)))
                art |= l->worldTransform(0).mapRect(d->bounds());
        }
        // No further than half a page: more than that is out of place.
        const double more = scene.height / 2.0;
        return art & paper.adjusted(0, -more, 0, more);
    }

} // namespace

PagePictures::PagePictures(Document *doc, QObject *parent)
    : QObject(parent)
    , m_doc(doc)
{
    const auto edited = [this]() {
        const QString name = m_doc->scene().timelineName;
        if (const auto it = m_pictures.find(name); it != m_pictures.end())
            it->stale = true;
        if (m_running.name == name)
            m_changedMeanwhile = true;
    };
    connect(doc, &Document::sceneChanged, this, edited);
    connect(doc, &Document::paletteChanged, this, edited);
    connect(doc, &Document::projectReplaced, this, [this]() {
        m_queue.clear();
        m_pictures.clear();
        m_bytes = 0;
        m_running = {};
    });
    connect(&m_watcher, &QFutureWatcher<Picture>::finished, this, [this]() {
        if (!m_running.name.isEmpty()) {
            Picture made = m_watcher.result();
            made.stale = std::exchange(m_changedMeanwhile, false);
            made.used = ++m_clock;
            made.who = m_running.who;
            Picture &slot = m_pictures[m_running.name];
            m_bytes += made.image.sizeInBytes() - slot.image.sizeInBytes();
            slot = std::move(made);
            trim();
            emit changed();
        }
        m_running = {};
        next();
    });
}

PagePictures::~PagePictures()
{
    m_queue.clear();
    m_watcher.waitForFinished();
}

bool PagePictures::isStrip() const
{
    const Scene &s = m_doc->scene();
    return s.kind == ProjectKind::Webtoon && !s.symbol && pages::names(s).size() > 1;
}

void PagePictures::want(const QString &name, const Scene &scene, double scale)
{
    if (m_running.name == name && !m_changedMeanwhile && m_running.scale >= scale * 0.99)
        return;
    m_queue.removeIf([&](const Job &j) { return j.name == name; });
    // A copy that shares the artwork takes no time.
    m_queue.prepend({ name, scale, std::shared_ptr<Scene>(scene.snapshotOfPage(0)), scene.root.get() });
    while (m_queue.size() > 6)
        m_queue.removeLast(); // Scrolled past
    next();
}

void PagePictures::next()
{
    if (m_queue.isEmpty() || m_watcher.isRunning() || !m_running.name.isEmpty())
        return;
    m_running = m_queue.takeFirst();
    m_changedMeanwhile = false;
    m_watcher.setFuture(QtConcurrent::run([scene = m_running.scene, scale = m_running.scale]() {
        fillops::detachScenePaths(*scene);
        Picture out;
        out.scale = scale;
        out.rect = extent(*scene);
        const QSize size(std::max(1, int(std::ceil(out.rect.width() * scale - 0.01))),
            std::max(1, int(std::ceil(out.rect.height() * scale - 0.01))));
        out.rect.setSize(QSizeF(size) / scale); // Pixel for pixel, never squeezed
        out.image = QImage(size, QImage::Format_ARGB32_Premultiplied);
        if (out.image.isNull())
            return out;
        out.image.fill(Qt::transparent);
        QPainter p(&out.image);
        p.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
        p.scale(scale, scale);
        p.translate(-out.rect.topLeft());
        Renderer::Options o;
        o.drawBackground = false;
        Renderer::drawLayer(p, *scene, *scene->root, 0, o);
        return out;
    }));
}

void PagePictures::trim()
{
    while (m_bytes > kMostBytes && m_pictures.size() > 1) {
        auto oldest = m_pictures.begin();
        for (auto it = m_pictures.begin(); it != m_pictures.end(); ++it)
            if (it->used < oldest->used)
                oldest = it;
        m_bytes -= oldest->image.sizeInBytes();
        m_pictures.erase(oldest);
    }
}

void PagePictures::paint(QPainter &p, const QRectF &view, double scale, bool withCurrent,
    const std::function<void()> &afterPapers)
{
    const QVector<pages::Place> strip = pages::strip(m_doc->scene());
    const auto shown = [&](const pages::Place &place) {
        return (!place.current || withCurrent) && place.rect.intersects(view);
    };
    for (const pages::Place &place : strip)
        if (shown(place))
            p.fillRect(place.rect, place.scene->backgroundColor);
    if (afterPapers)
        afterPapers();
    for (const pages::Place &place : strip) {
        // A line may come over from a page that is just out of sight.
        const double reach = place.scene->height / 2.0;
        if ((place.current && !withCurrent) || !place.rect.adjusted(0, -reach, 0, reach).intersects(view))
            continue;
        const double sharp = level(scale, *place.scene);
        auto it = m_pictures.find(place.name);
        const void *who = place.scene->root.get();
        if (it != m_pictures.end() && it->who && it->who != who) {
            // Another page by the old one's name.
            m_bytes -= it->image.sizeInBytes();
            m_pictures.erase(it);
            it = m_pictures.end();
        }
        if (it == m_pictures.end() || it->stale || it->scale < sharp * 0.99)
            want(place.name, *place.scene, sharp);
        if (it == m_pictures.end())
            continue;
        it->used = ++m_clock;
        p.save();
        p.setTransform(place.toStage, true);
        if (!it->image.isNull()) {
            // Whole pixels, and one more at the edges of the paper: the page
            // that follows begins somewhere within a pixel.
            const QTransform t = p.transform();
            if (t.type() <= QTransform::TxScale && t.m11() > 0) {
                const QRectF r = t.mapRect(it->rect);
                const QPointF from(std::floor(r.left() + 0.01), std::floor(r.top() + 0.01));
                const QPointF to(std::ceil(r.right() - 0.01), std::ceil(r.bottom() - 0.01));
                p.setTransform({});
                p.drawImage(QRectF(from, to), it->image);
                p.setTransform(t);
            } else {
                p.drawImage(it->rect, it->image);
            }
        }
        if (!it->seen.isNull())
            p.drawImage(it->seenRect, it->seen);
        p.restore();
    }
}

void PagePictures::standIn(const QString &name, const QImage &image, const QRectF &rect)
{
    Picture &p = m_pictures[name];
    p.stale = true;
    p.seen = image;
    p.seenRect = rect;
}

void PagePictures::finish()
{
    while (m_watcher.isRunning() || !m_running.name.isEmpty() || !m_queue.isEmpty()) {
        m_watcher.waitForFinished();
        QCoreApplication::sendPostedEvents(&m_watcher);
        QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
    }
}

} // namespace wp
