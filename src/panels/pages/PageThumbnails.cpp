#include "panels/pages/PageThumbnails.h"

#include "core/Document.h"
#include "core/Pages.h"
#include "core/Scene.h"
#include "render/Renderer.h"
#include "tools/inkpaint/FillOps.h"

#include <QCoreApplication>
#include <QPainter>
#include <QtConcurrent>

#include <algorithm>

namespace wp {

namespace {

    constexpr int kMostWishes = 40; // More than a screen full: the rest was scrolled past

    QImage drawPage(Scene &scene, const QSize &box)
    {
        fillops::detachScenePaths(scene);
        const QRectF paper = scene.cameraMatrixAt(0).mapRect(scene.cameraRect());
        if (paper.isEmpty())
            return {};
        const double scale = std::min(box.width() / paper.width(), box.height() / paper.height());
        QImage out(std::max(1, qRound(paper.width() * scale)), std::max(1, qRound(paper.height() * scale)),
            QImage::Format_ARGB32_Premultiplied);
        if (out.isNull())
            return out;
        out.fill(scene.backgroundColor.isValid() ? scene.backgroundColor : QColor(Qt::white));
        QPainter p(&out);
        p.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
        p.scale(scale, scale);
        p.translate(-paper.topLeft());
        Renderer::Options o;
        o.drawBackground = false;
        Renderer::drawLayer(p, scene, *scene.root, 0, o);
        return out;
    }

} // namespace

PageThumbnails::PageThumbnails(Document *doc, QObject *parent)
    : QObject(parent)
    , m_doc(doc)
{
    m_pool.setMaxThreadCount(1);
    m_pool.setThreadPriority(QThread::LowPriority);
    connect(&m_watcher, &QFutureWatcher<QImage>::finished, this, [this]() {
        const QString page = m_running.page;
        if (!page.isEmpty()) {
            Entry &e = m_entries[page];
            const QImage image = m_watcher.result();
            m_bytes += image.sizeInBytes() - e.image.sizeInBytes();
            e.image = image;
            e.box = m_running.box;
            e.who = m_runningWho;
            e.stale = m_runningStale;
            e.used = ++m_clock;
            ++m_made;
            trim();
        }
        m_running = {};
        next();
        if (!page.isEmpty())
            emit ready(page);
    });
}

PageThumbnails::~PageThumbnails()
{
    m_queue.clear();
    m_watcher.waitForFinished();
}

QImage PageThumbnails::picture(const QString &page, const QSize &box)
{
    const Scene *scene = pages::find(m_doc->scene(), page);
    if (!scene)
        return {};
    const auto it = m_entries.find(page);
    const bool mine = it != m_entries.end() && it->who == scene->root.get();
    if (mine) {
        it->used = ++m_clock;
        if (!it->stale && it->box == box)
            return it->image;
    }
    const bool running = m_running.page == page && m_running.box == box && !m_runningStale
        && m_runningWho == scene->root.get();
    if (!running) {
        m_queue.removeIf([&](const Wish &w) { return w.page == page; });
        m_queue.prepend({ page, box });
        while (m_queue.size() > kMostWishes)
            m_queue.removeLast();
        next();
    }
    return mine ? it->image : QImage();
}

void PageThumbnails::next()
{
    while (!m_queue.isEmpty() && m_running.page.isEmpty() && !m_watcher.isRunning()) {
        const Wish wish = m_queue.takeFirst();
        const Scene *scene = pages::find(m_doc->scene(), wish.page);
        if (!scene)
            continue;
        m_running = wish;
        m_runningWho = scene->root.get();
        m_runningStale = false;
        // A copy that shares the artwork takes no time.
        std::shared_ptr<Scene> copy(scene->snapshotOfPage(0));
        m_watcher.setFuture(QtConcurrent::run(&m_pool, [copy, box = wish.box]() { return drawPage(*copy, box); }));
    }
}

void PageThumbnails::touch(const QString &page)
{
    if (const auto it = m_entries.find(page); it != m_entries.end())
        it->stale = true;
    if (m_running.page == page)
        m_runningStale = true;
}

void PageThumbnails::touchAll()
{
    for (Entry &e : m_entries)
        e.stale = true;
    m_runningStale = true;
}

void PageThumbnails::clear()
{
    m_queue.clear();
    m_entries.clear();
    m_bytes = 0;
    m_running = {};
}

void PageThumbnails::trim()
{
    while (m_bytes > m_limit && m_entries.size() > 1) {
        auto oldest = m_entries.begin();
        for (auto it = m_entries.begin(); it != m_entries.end(); ++it)
            if (it->used < oldest->used)
                oldest = it;
        m_bytes -= oldest->image.sizeInBytes();
        m_entries.erase(oldest);
    }
}

void PageThumbnails::finish()
{
    while (m_watcher.isRunning() || !m_running.page.isEmpty() || !m_queue.isEmpty()) {
        m_watcher.waitForFinished();
        QCoreApplication::sendPostedEvents(&m_watcher);
        QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
    }
}

} // namespace wp
