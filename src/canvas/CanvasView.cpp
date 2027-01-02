#include "agent/Journal.h"
#include "render/LayerBlend.h"
#include "canvas/CanvasView.h"
#include "canvas/BrushCursor.h"
#include "render/gpu/Presentation.h"
#include "canvas/CameraPath.h"
#include "canvas/PagePictures.h"
#include "tools/ModifierKeys.h"
#include "tools/symbols/SymbolEditing.h"
#include "canvas/StripControls.h"
#include "canvas/gestures/TouchGestures.h"
#include "tools/CelNavigation.h"
#include "core/EffectParams.h"

#include "app/CelReferences.h"
#include "app/Preferences.h"
#include "app/pen/PenButtons.h"
#include "app/pen/PenEventMapping.h"
#include "app/Theme.h"
#include "core/Document.h"
#include "guides/GuideMath.h"
#include "render/EffectSpill.h"
#include "render/MachineMemory.h"
#include "render/Renderer.h"
#include "tools/ToolManager.h"
#include "tools/inkpaint/FillOps.h"
#include "tools/rig/RigTool.h"
#include "tools/select/TransformTool.h"
#include "tools/shapes/ShapeTool.h"

#include <QApplication>
#include <QBackingStore>
#include <QDateTime>
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QHash>
#include <QKeyEvent>
#include <QLineF>
#include <QNativeGestureEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPolygonF>
#include <QThread>
#include <QSet>
#include <QTabletEvent>
#include <QtMath>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <functional>
#include <optional>
#include <tuple>

namespace wp {

static const Scene *toolPreview(Tool *tool);

namespace {
    // Logical pixels after which the screen's pixels line up again (1.5: 2),
    // so that a part can be redrawn exactly; 0 for an odd scale.
    int wholePixelStep(double dpr)
    {
        for (int k = 1; k <= 20; ++k)
            if (std::abs(k * dpr - std::round(k * dpr)) < 1e-6)
                return k;
        return 0;
    }

    QList<const CanvasView *> &canvases()
    {
        static QList<const CanvasView *> list;
        return list;
    }

    constexpr double kMinZoom = 0.02;
    constexpr double kMaxZoom = 64.0;
} // namespace

CanvasView::CanvasView(Document *doc, QWidget *parent)
    : QWidget(parent)
    , m_doc(doc)
{
    canvases().append(this);
    m_prefetchPool.setMaxThreadCount(1);
    const int frameMiB = gpu::Options::load().frameMiB;
    m_frameMemory = qsizetype(frameMiB ? frameMiB : machine::frameCacheMiB()) << 20;
    m_frames.setBudget(m_frameMemory);
    setObjectName(QStringLiteral("canvas"));
    setMouseTracking(true);
    setTabletTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    setAttribute(Qt::WA_OpaquePaintEvent);
    setAttribute(Qt::WA_AcceptTouchEvents, true);
    m_touch = new TouchGestures(this);
    setMinimumSize(200, 150);

    m_flipTimer.setTimerType(Qt::PreciseTimer);
    connect(&m_flipTimer, &QTimer::timeout, this, [this]() { flipAdvance(1); });
    connect(doc, &Document::currentFrameChanged, this, [this]() { stopFlip(); });
    connect(doc, &Document::currentLayerChanged, this, [this]() { stopFlip(); });
    connect(doc, &Document::agentDrawingChanged, this, qOverload<>(&QWidget::update));
    connect(doc, &Document::documentReset, this, [this]() {
        stopFlip();
        Renderer::clearThreadCaches();
        m_nodeCache.clear();
    });
    connect(doc, &Document::nodesChanged, this, [this]() {
        // The pictures of the graph take half of the frames' memory.
        const bool graph = !m_doc->scene().nodes.isEmpty();
        m_frames.setBudget(graph ? m_frameMemory / 2 : m_frameMemory);
        if (!graph)
            m_nodeCache.clear();
    });

    connect(doc, &Document::sceneChanged, this, &CanvasView::clearBlendPreview);
    connect(doc, &Document::currentLayerChanged, this, &CanvasView::clearBlendPreview);
    connect(doc, &Document::documentReset, this, &CanvasView::clearBlendPreview);
    auto dirty = [this]() { invalidate(); };
    connect(doc, &Document::sceneChanged, this, &CanvasView::onSceneChanged);
    connect(doc, &Document::currentFrameChanged, this, [this]() {
        // Scrubbing changes the playhead as part of its own drag.
        if (!tool() || tool()->id() != QLatin1String("scrub"))
            cancelGesture();
        // Not invalidate(): the frame cache stays valid across frames.
        m_dirty = true;
        m_frameChanged = true;
        update();
    });
    connect(doc, &Document::currentLayerChanged, this, [this]() {
        cancelGesture();
        // The picture depends on the current layer only with the light table,
        // highlight mode or onion skins (of the current layer); otherwise the
        // cached frames stay valid and only the split caches are redone.
        const ViewOptions &view = m_doc->viewOptions();
        if (view.lightTable || view.showCurrentArtLayerOnly || m_doc->onionSkin().enabled) {
            invalidate();
        } else {
            m_dirty = true;
            update();
        }
    });
    connect(doc, &Document::selectionChanged, this, [this]() {
        m_antsStage = m_doc->selection().outline();
        m_antsXf = QTransform();
        m_antsView = QPainterPath();
        update();
    });
    m_antsStage = doc->selection().outline();
    connect(doc, &Document::viewOptionsChanged, this, dirty);
    connect(doc, &Document::onionSkinChanged, this, dirty);
    connect(doc, &Document::documentReset, this, [this]() {
        cancelGesture();
        pageSwitched();
        m_runCache.clear();
        invalidate(); // New content: no moved preview of the old document
    });
    connect(doc, &Document::projectReplaced, this, [this]() {
        m_places.clear(); // documentReset follows and shows the new project whole
    });
    connect(doc, &Document::pagesChanged, this, [this]() {
        placePages();
        invalidate();
    });
    m_strip = std::make_unique<StripControls>(this);
    m_strip->setPlaces(&m_places);
    connect(doc, &Document::sceneSettingsChanged, this, &CanvasView::placePages);
    connect(doc, &Document::cameraChanged, this, &CanvasView::placePages);
    m_pages = new PagePictures(doc, this);
    connect(m_pages, &PagePictures::changed, this, [this]() { m_viewMoved ? update() : invalidate(); });
    m_scrollTimer.setTimerType(Qt::PreciseTimer);
    m_scrollTimer.setInterval(8);
    connect(&m_scrollTimer, &QTimer::timeout, this, [this]() {
        // Quick at first, then gently to rest.
        const double step = std::abs(m_scrollRest) < 1 ? m_scrollRest : m_scrollRest * 0.22;
        m_scrollRest -= step;
        scrollBy(step, false);
        if (qFuzzyIsNull(m_scrollRest)) {
            m_scrollTimer.stop();
            // Comes to rest on whole pixels, where the art is sharpest.
            if (!m_places.isEmpty() && m_rotation == 0) {
                const double dpr = devicePixelRatioF(), y = mapToView(m_places.first().rect.topLeft()).y() * dpr;
                panBy({ 0, (std::round(y) - y) / dpr });
            }
        }
    });
    m_restTimer.setSingleShot(true);
    m_restTimer.setInterval(40);
    connect(&m_restTimer, &QTimer::timeout, this, [this]() {
        m_predictor.clear();
        repaintOverlay();
    });
    placePages();
    m_draftTimer.setSingleShot(true);
    m_draftTimer.setInterval(80);
    connect(&m_draftTimer, &QTimer::timeout, this, [this]() {
        if (QGuiApplication::mouseButtons() != Qt::NoButton) {
            m_draftTimer.start();
            return;
        }
        m_draft = false;
        invalidate();
    });
    m_refineTimer.setSingleShot(true);
    m_refineTimer.setInterval(150);
    connect(&m_refineTimer, &QTimer::timeout, this, [this]() {
        if (m_viewMoved)
            invalidate();
    });
}

CanvasView::~CanvasView()
{
    m_prefetchPool.waitForDone();
    canvases().removeOne(this);
}

bool CanvasView::isBusy() const
{
    return m_toolPressed || m_nav != Nav::None || m_refineTimer.isActive() || m_scrollTimer.isActive();
}

bool CanvasView::anyBusy()
{
    return std::any_of(canvases().cbegin(), canvases().cend(), [](const CanvasView *c) { return c->isBusy(); });
}

void CanvasView::setToolManager(ToolManager *tools)
{
    m_tools = tools;
    connect(tools, &ToolManager::currentToolChanged, this, [this](Tool *t) {
        updateCursor();
        update();
        if (t)
            connect(t, &Tool::overlayChanged, this, &CanvasView::repaintOverlay, Qt::UniqueConnection);
    });
    for (Tool *t : tools->tools())
        connect(t, &Tool::overlayChanged, this, &CanvasView::repaintOverlay, Qt::UniqueConnection);
    updateCursor();
}

Tool *CanvasView::tool() const
{
    return m_tools ? m_tools->currentTool() : nullptr;
}

namespace {
    std::atomic<bool> &frameCacheFlag()
    {
        static std::atomic<bool> flag { qEnvironmentVariableIntValue("WIDERPRO_NO_FRAME_CACHE")
            == 0 };
        return flag;
    }
} // namespace

void CanvasView::setFrameCacheEnabled(bool enabled)
{
    frameCacheFlag() = enabled;
}

void CanvasView::invalidate()
{
    clearFrameCache();
    m_dirty = true;
    update();
}

void CanvasView::clearFrameCache()
{
    ++m_cacheGeneration;
    if (m_frames.isEmpty())
        return;
    m_frames.clear();
    emit cachedFramesChanged();
}

void CanvasView::setFrameCacheBudget(qsizetype bytes)
{
    clearFrameCache();
    m_frameMemory = bytes;
    m_frames.setBudget(bytes);
}

void CanvasView::storeFrame(int frame)
{
    if (!frameCacheFlag() || m_current.isNull())
        return;
    if (machine::isLow()) { // Held pictures give way
        clearFrameCache();
        return;
    }
    QImage picture = m_below.isNull() ? m_current : m_below.copy();
    if (!m_below.isNull()) {
        QPainter p(&picture);
        p.drawImage(QPointF(0, 0), m_current);
        if (!m_above.isNull())
            p.drawImage(QPointF(0, 0), m_above);
    }
    if (m_frames.put(frame, FrameStore::pack(picture), m_playing ? m_doc->currentFrame() : -1,
            m_playLast - m_playFirst + 1))
        emit cachedFramesChanged();
}

void CanvasView::setPlaying(bool playing, int first, int last)
{
    m_playing = playing;
    m_playFirst = first;
    m_playLast = std::max(first, last);
    if (playing)
        prefetch();
    else if (std::exchange(m_halfPlay, false))
        invalidate(); // Sharp again
}

// Makes the next frame the playhead will come to and that is not held yet, from
// a copy of the scene, on a thread of its own. One at a time.
void CanvasView::prefetch()
{
    if (!m_playing || m_prefetching || !frameCacheFlag() || m_viewMoved || m_current.isNull()
        || QThread::idealThreadCount() < 2 || machine::isLow())
        return;
    const ViewOptions &view = m_doc->viewOptions();
    // What depends on the interface thread is left to it.
    if (m_pages->isStrip() || m_doc->onionSkin().enabled || view.soloLayer || view.checkView != CheckView::None
        || view.multiFrame || shownOverride().first != 0 || toolPreview(tool()) || m_blendPreview)
        return;
    const int count = m_playLast - m_playFirst + 1;
    const int now = std::clamp(m_doc->currentFrame(), m_playFirst, m_playLast);
    // No room left: only what comes sooner than the frame needed last pays off.
    const qsizetype each = m_frames.isEmpty() ? 0 : m_frames.bytes() / m_frames.frames().size();
    const bool full = m_frames.bytes() + each > m_frames.budget();
    int latest = 0;
    for (int f : m_frames.frames())
        latest = std::max(latest, ((f - now) % count + count) % count);
    int frame = -1;
    for (int d = 1; d < count && frame < 0; ++d) {
        const int f = m_playFirst + (now - m_playFirst + d) % count;
        if (!m_frames.contains(f)) {
            if (full && d > latest)
                return;
            frame = f;
        }
    }
    if (frame < 0)
        return;
    std::shared_ptr<Scene> copy = m_doc->scene().snapshotForFrame(frame);
    fillops::detachScenePaths(*copy);
    const double dpr = devicePixelRatioF();
    const QSize size(int(width() * dpr), int(height() * dpr));
    Renderer::Options opt = renderOptions();
    const QTransform xf = stageToView();
    const bool smooth = m_zoom < 2.0;
    const QColor pasteboard = Theme::colors().pasteboard;
    m_prefetching = true;
    m_prefetchPool.start([=, this, generation = m_cacheGeneration]() {
        QImage img(size, QImage::Format_ARGB32_Premultiplied);
        img.setDevicePixelRatio(dpr);
        img.fill(pasteboard);
        {
            QPainter p(&img);
            p.setRenderHint(QPainter::Antialiasing, true);
            p.setRenderHint(QPainter::SmoothPixmapTransform, smooth);
            p.setTransform(xf);
            Renderer::paintCheckBackground(p, copy->cameraMatrixAt(frame).map(QPolygonF(copy->cameraRect())),
                opt.checkView, copy->backgroundColor);
            Renderer::drawLayer(p, *copy, *copy->root, frame, opt);
        }
        FrameStore::Packed packed = FrameStore::pack(img);
        QMetaObject::invokeMethod(
            this,
            [this, frame, generation, packed]() {
                m_prefetching = false;
                bool kept = true;
                if (generation == m_cacheGeneration) {
                    kept = m_frames.put(frame, packed, m_doc->currentFrame(), m_playLast - m_playFirst + 1);
                    if (kept)
                        emit cachedFramesChanged();
                }
                if (kept)
                    prefetch();
            },
            Qt::QueuedConnection);
    });
}

void CanvasView::viewMoved()
{
    clearFrameCache();
    m_fitted = false;
    m_viewMoved = true;
    m_refineTimer.start(); // Restarts while the view keeps moving
    update();
}

// ---------------------------------------------------------------------------
// View transform

QTransform CanvasView::stageToView() const
{
    QTransform t;
    t.translate(width() / 2.0 + m_pan.x(), height() / 2.0 + m_pan.y());
    t.rotate(m_rotation);
    t.scale(m_mirror ? -m_zoom : m_zoom, m_zoom);
    return t;
}

QTransform CanvasView::viewToStage() const
{
    return stageToView().inverted();
}

void CanvasView::setZoom(double zoom)
{
    setZoomAt(zoom, QPointF(width() / 2.0, height() / 2.0));
}

void CanvasView::setZoomAt(double zoom, const QPointF &anchor)
{
    zoom = std::clamp(zoom, kMinZoom, kMaxZoom);
    if (qFuzzyCompare(zoom, m_zoom))
        return;
    const QPointF stagePt = mapToStage(anchor);
    m_zoom = zoom;
    m_pan += anchor - mapToView(stagePt);
    viewMoved();
    emit viewChanged();
}

void CanvasView::setRotation(double degrees)
{
    degrees = std::fmod(degrees, 360.0);
    if (degrees > 180)
        degrees -= 360;
    if (degrees < -180)
        degrees += 360;
    if (qFuzzyCompare(degrees + 1000, m_rotation + 1000))
        return;
    // Rotate around the widget centre.
    const QPointF c(width() / 2.0, height() / 2.0);
    const QPointF stagePt = mapToStage(c);
    m_rotation = degrees;
    m_pan += c - mapToView(stagePt);
    viewMoved();
    emit viewChanged();
}

void CanvasView::setMirrored(bool mirrored)
{
    if (mirrored == m_mirror)
        return;
    const QPointF c(width() / 2.0, height() / 2.0);
    const QPointF stagePt = mapToStage(c);
    m_mirror = mirrored;
    m_pan += c - mapToView(stagePt);
    viewMoved();
    emit viewChanged();
}

void CanvasView::zoomIn()
{
    static const double steps[] = { 0.02, 0.05, 0.1, 0.125, 0.25, 0.33, 0.5, 0.67, 0.75, 1, 1.5, 2,
        3, 4, 6, 8, 12, 16, 24, 32, 48, 64 };
    for (double s : steps)
        if (s > m_zoom * 1.001) {
            setZoom(s);
            return;
        }
}

void CanvasView::zoomOut()
{
    static const double steps[] = { 64, 48, 32, 24, 16, 12, 8, 6, 4, 3, 2, 1.5, 1, 0.75, 0.67, 0.5,
        0.33, 0.25, 0.125, 0.1, 0.05, 0.02 };
    for (double s : steps)
        if (s < m_zoom * 0.999) {
            setZoom(s);
            return;
        }
}

void CanvasView::fitStageRect(const QRectF &r)
{
    if (r.isEmpty() || width() < 10 || height() < 10)
        return;
    const double margin = 14;
    m_rotation = 0;
    m_zoom = std::clamp(
        std::min((width() - margin * 2) / r.width(), (height() - margin * 2) / r.height()),
        kMinZoom, kMaxZoom);
    m_pan = QPointF(0, 0);
    m_pan = QPointF(width() / 2.0, height() / 2.0) - mapToView(r.center());
    viewMoved();
    emit viewChanged();
}

void CanvasView::setView(const View &v)
{
    if (v.fitted)
        return resetView(); // The window may have another size by now
    m_zoom = v.zoom;
    m_rotation = v.rotation;
    m_pan = v.pan;
    m_mirror = v.mirror;
    m_fitted = false;
    invalidate();
    emit viewChanged();
}

void CanvasView::resetView()
{
    m_mirror = false;
    fitCamera();
}

void CanvasView::fitCamera()
{
    const Scene &s = m_doc->scene();
    if (isScrolled() && width() > 50) {
        // As wide as it is read, from its upper edge.
        const QRectF page = s.cameraMatrixAt(0).mapRect(s.cameraRect());
        m_rotation = 0;
        m_zoom = std::clamp(std::min(1.0, (width() - 28.0) / page.width()), kMinZoom, kMaxZoom);
        m_pan = {};
        m_pan = QPointF(width() / 2.0, 24) - mapToView({ page.center().x(), page.top() });
        m_fitted = false;
        viewMoved();
        emit viewChanged();
        return;
    }
    fitStageRect(s.cameraMatrixAt(m_doc->currentFrame()).mapRect(s.cameraRect()));
    m_fitted = true;
}

void CanvasView::resetRotation()
{
    setRotation(0);
}

void CanvasView::panBy(const QPointF &viewDelta)
{
    if (viewDelta.isNull())
        return;
    m_pan += viewDelta;
    viewMoved();
    emit viewChanged();
}

void CanvasView::frameCurrentDrawing()
{
    Layer *l = m_doc->currentLayer();
    const Drawing *d = m_doc->currentDrawing();
    if (!l || !d || d->bounds().isEmpty()) {
        resetView();
        return;
    }
    fitStageRect(l->worldTransform(m_doc->currentFrame()).mapRect(d->bounds()));
}

// ---------------------------------------------------------------------------
// A strip of pages

bool CanvasView::isScrolled() const
{
    return m_doc->scene().kind == ProjectKind::Webtoon;
}

void CanvasView::placePages()
{
    m_places = isScrolled() ? pages::strip(m_doc->scene()) : QVector<pages::Place>();
    for (pages::Place &p : m_places)
        p.scene = nullptr; // Only the places are kept
}

std::pair<int, int> CanvasView::pagesInView() const
{
    std::pair<int, int> out { -1, -1 };
    if (m_places.isEmpty())
        return out;
    const QRectF view = viewToStage().mapRect(QRectF(rect()));
    for (int i = 0; i < m_places.size(); ++i)
        if (m_places[i].rect.bottom() > view.top() && m_places[i].rect.top() < view.bottom()) {
            if (out.first < 0)
                out.first = i;
            out.second = i;
        }
    return out;
}

void CanvasView::pageSwitched()
{
    const QString name = m_doc->scene().timelineName;
    const auto now = std::find_if(m_places.cbegin(), m_places.cend(), [&](const auto &p) { return p.name == name; });
    const auto before = std::find_if(m_places.cbegin(), m_places.cend(), [](const auto &p) { return p.current; });
    if (!isScrolled() || now == m_places.cend() || before == m_places.cend()) {
        placePages();
        resetView();
        return;
    }
    if (now->current)
        return;
    // The page that was left keeps its looks until its own picture is there.
    if (!m_current.isNull() && m_rotation == 0 && !m_mirror && !m_viewMoved) {
        const qreal dpr = devicePixelRatioF();
        const QRectF paper = before->rect & viewToStage().mapRect(QRectF(rect()));
        const QRect part = stageToView().mapRect(paper).toAlignedRect() & rect();
        if (!part.isEmpty()) {
            QImage seen(part.size() * dpr, QImage::Format_ARGB32_Premultiplied);
            seen.setDevicePixelRatio(dpr);
            QPainter p(&seen);
            for (const QImage *plane : { &m_below, &m_current, &m_above })
                if (!plane->isNull())
                    p.drawImage(-part.topLeft(), *plane);
            p.end();
            seen.setDevicePixelRatio(1);
            m_pages->standIn(before->name, seen, viewToStage().mapRect(QRectF(part)) & before->rect);
        }
    }
    m_pan += stageToView().map(now->toStage.map(QPointF())) - stageToView().map(QPointF());
    placePages();
    viewMoved();
    emit viewChanged();
}

void CanvasView::showPage(int index)
{
    if (!m_doc->goToPage(index) || !isScrolled())
        return;
    const Scene &s = m_doc->scene();
    const QRectF page = s.cameraMatrixAt(0).mapRect(s.cameraRect());
    scrollBy(mapToView(page.topLeft()).y() - 24);
}

void CanvasView::scrollBy(double pixels, bool smooth)
{
    if (smooth) {
        m_scrollRest += pixels;
        if (!m_scrollTimer.isActive())
            m_scrollTimer.start();
        return;
    }
    if (m_places.isEmpty())
        return;
    // Up to where a little of the strip is still to be seen.
    const double top = mapToView(m_places.first().rect.topLeft()).y(),
                 bottom = mapToView(m_places.last().rect.bottomLeft()).y();
    pixels = std::clamp(pixels, std::min(0.0, top - height() * 0.5), std::max(0.0, bottom - height() * 0.5));
    if (qFuzzyIsNull(pixels)) {
        m_scrollRest = 0;
        return;
    }
    panBy({ 0, -pixels });
}

QRectF CanvasView::newPageButton() const
{
    if (m_places.isEmpty() || m_rotation != 0)
        return {};
    const QRectF last = stageToView().mapRect(m_places.last().rect);
    const double w = std::min(220.0, std::max(120.0, last.width() * 0.5));
    return QRectF(last.center().x() - w / 2, last.bottom() + 16, w, 40);
}

void CanvasView::paintNewPageButton(QPainter &p) const
{
    const QRectF r = newPageButton();
    if (r.isEmpty() || !r.intersects(QRectF(rect())))
        return;
    const auto &c = Theme::colors();
    const bool over = m_hovering && r.contains(m_hoverView);
    p.save();
    p.setPen(QPen(over ? c.accent : c.textDim, 1.4, Qt::DashLine));
    p.setBrush(over ? QBrush(c.base) : QBrush(Qt::NoBrush));
    p.drawRoundedRect(r, 10, 10);
    p.setPen(over ? c.text : c.textDim);
    p.drawText(r, Qt::AlignCenter, tr("+  New part"));
    p.restore();
}

bool CanvasView::enterPage(const QPointF &viewPos)
{
    if (!isScrolled())
        return false;
    if (m_strip->press(viewPos))
        return true;
    if (newPageButton().contains(viewPos)) {
        m_doc->addPage(int(m_doc->pages().size()) - 1);
        return true;
    }
    const QPointF at = mapToStage(viewPos);
    for (qsizetype i = 0; i < m_places.size(); ++i)
        if (!m_places[i].current && at.y() >= m_places[i].rect.top() && at.y() < m_places[i].rect.bottom()) {
            m_doc->goToPage(int(i));
            break;
        }
    return false;
}

void CanvasView::paintPaper(QPainter &p, const Scene &scene, int frame) const
{
    const auto own = [&]() {
        // One node shown alone lies on dark squares: what is clear can be told
        // from what is white, and light shows.
        const Node *looked = scene.nodes.node(m_doc->viewOptions().viewNode);
        if (looked && looked != scene.nodes.mainOutput()) {
            QImage tile(16, 16, QImage::Format_RGB32);
            for (int y = 0; y < 16; ++y)
                for (int x = 0; x < 16; ++x)
                    tile.setPixel(x, y, ((x / 8 + y / 8) % 2) ? qRgb(52, 54, 60) : qRgb(74, 76, 84));
            QBrush squares(tile);
            squares.setTransform(p.transform().inverted());
            p.save();
            p.setPen(Qt::NoPen);
            p.setBrush(squares);
            p.drawPolygon(scene.cameraMatrixAt(frame).map(QPolygonF(scene.cameraRect())));
            p.restore();
            return;
        }
        Renderer::paintCheckBackground(p, scene.cameraMatrixAt(frame).map(QPolygonF(scene.cameraRect())),
            m_doc->viewOptions().checkView, scene.backgroundColor);
    };
    if (!m_pages->isStrip()) {
        own();
        if (scene.symbol)
            SymbolEditing::of(*m_doc).paintContext(p);
        return;
    }
    // First all papers, then the art of the other pages, so that lines which
    // run over an edge lie on the paper of the next page.
    p.save();
    m_pages->paint(p, viewToStage().mapRect(QRectF(rect())), m_zoom * devicePixelRatioF(), false, [&]() {
        if (m_rotation != 0 || m_doc->viewOptions().checkView != CheckView::None)
            return own();
        // Only whole pixels of paper, or it would shine through as a hair line
        // where one page follows the other.
        const QTransform t = p.transform();
        const QRectF r = t.mapRect(scene.cameraMatrixAt(frame).mapRect(scene.cameraRect()));
        p.setTransform({});
        p.fillRect(QRectF(QPointF(std::round(r.left()), std::ceil(r.top() - 0.01)),
                       QPointF(std::round(r.right()), std::floor(r.bottom() + 0.01))),
            scene.backgroundColor);
        p.setTransform(t);
    });
    p.restore();
}

// ---------------------------------------------------------------------------
// Painting

static const TransformTool *performing(Tool *tool)
{
    const auto *transform = qobject_cast<TransformTool *>(tool);
    return transform && transform->performancePreview() ? transform : nullptr;
}

static const Scene *toolPreview(Tool *tool)
{
    if (const auto *take = performing(tool))
        return take->performancePreview();
    if (auto *rig = dynamic_cast<RigTool *>(tool))
        return rig->restPreview();
    const auto *shape = qobject_cast<DragShapeTool *>(tool);
    return shape ? shape->liquidPreview() : nullptr;
}

void CanvasView::onSceneChanged()
{
    clearFrameCache(); // Content changed: every cached frame is outdated
    // A change limited to the current layer only needs that layer redrawn, or,
    // where layers are mixed into one picture, only the place it changed.
    const Uid scope = m_doc->changeScope();
    const bool current = scope && scope == m_doc->currentLayerUid() && !m_dirty;
    const bool split = current && m_split && m_splitLayer == scope;
    const bool whole = current && !m_split && !m_current.isNull();
    if (split || whole) {
        const QRectF area = m_doc->changeArea();
        const bool pending = m_dirtyCurrent && m_dirtyRect.isEmpty(); // All of it already
        if (!area.isEmpty() && !pending) {
            if (const auto spill = partSpill()) {
                // With room for the soft edge that scaling gives the pixels.
                const int soft = 2 + int(std::ceil(m_zoom));
                QRect part = stageToView().mapRect(area).toAlignedRect().adjusted(-soft, -soft, soft, soft);
                part = wholePixels(part.adjusted(-*spill, -*spill, *spill, *spill));
                m_dirtyCurrent = true;
                m_dirtyRect |= part;
                m_spill = *spill;
                if (!part.isEmpty())
                    update(part);
                return;
            }
        }
    }
    if (split)
        m_dirtyCurrent = true;
    else
        m_dirty = true;
    m_dirtyRect = QRect();
    // A slider dragged in a panel changes the scene many times a second: where
    // a whole render cannot keep up, show it coarse and sharpen on release.
    if (m_doc->changeArea().isEmpty() && !isBusy() && m_fullMs > 40
        && QGuiApplication::mouseButtons() != Qt::NoButton) {
        m_draft = true;
        m_draftTimer.start();
    }
    update();
}

// The rectangle grown to where the screen's pixels line up, within the view.
QRect CanvasView::wholePixels(QRect area) const
{
    if (const int step = wholePixelStep(devicePixelRatioF()); step > 1) {
        const auto down = [step](int v) { return int(std::floor(double(v) / step)) * step; };
        const auto up = [step](int v) { return int(std::ceil(double(v) / step)) * step; };
        area = QRect(QPoint(down(area.left()), down(area.top())),
            QPoint(up(area.right() + 1) - 1, up(area.bottom() + 1) - 1));
    }
    return area & rect();
}

// How far (view pixels) a change of the current layer can show beyond itself,
// and how far the effects around it must look. None: only a whole repaint is
// right.
std::optional<int> CanvasView::partSpill() const
{
    const Layer *l = m_doc->currentLayer();
    // A repeated canvas shows the change elsewhere too; check views read the
    // whole picture.
    // A small edit to the mask can change weights across the whole drawing.
    if (l && (l->rig || (l->parent && l->parent->rig)))
        return std::nullopt;
    if (!l || m_viewMoved || wholePixelStep(devicePixelRatioF()) <= 0 || l->wrapAround
        || m_doc->viewOptions().checkView != CheckView::None || toolPreview(tool()) || m_blendPreview)
        return std::nullopt;
    const double dpr = devicePixelRatioF();
    const int frame = m_doc->currentFrame();
    const double pixels = m_zoom * dpr;
    std::optional<double> spill;
    if (m_split) {
        const double own = std::sqrt(std::abs(l->worldTransform(frame).determinant()));
        spill = layerSpill(*l, frame, pixels * std::max(1.0, own));
    } else {
        spill = sceneSpill(m_doc->scene(), frame, pixels);
    }
    if (spill && !m_doc->scene().nodes.isEmpty()) {
        const auto graph = nodes::spill(m_doc->scene(), frame, pixels);
        spill = graph ? std::optional<double>(*spill + *graph) : std::nullopt;
    }
    if (!spill || *spill > 4096)
        return std::nullopt;
    return int(std::ceil(*spill / dpr));
}

QRectF CanvasView::cursorArea() const
{
    const Tool *t = tool();
    const double size = t ? t->brushCursorSize() : 0;
    if (!m_hovering || size <= 0)
        return {};
    const double r = std::max(1.5, size * m_zoom / 2.0) + 2;
    return QRectF(m_hoverView.x() - r, m_hoverView.y() - r, 2 * r, 2 * r);
}

void CanvasView::repaintOverlay()
{
    const Tool *t = tool();
    std::optional<QRectF> area;
    if (t && !m_flip.active && !m_overrideLayer && !toolPreview(tool()))
        area = t->overlayArea(*this);
    if (!area) {
        m_overlayRect = rect();
        update();
        return;
    }
    double width = 0;
    if (const QPolygonF lead = leadLine(&width); !lead.isEmpty())
        *area = area->united(lead.boundingRect().adjusted(-width, -width, width, width));
    const QRect now = area->united(cursorArea()).toAlignedRect().adjusted(-2, -2, 2, 2) & rect();
    // What was there goes, what is there now comes.
    const QRect both = now | m_overlayRect;
    m_overlayRect = now;
    if (!both.isEmpty())
        update(both);
}

void CanvasView::followPen(const QPointF &viewPos, qint64 timeMs)
{
    if (!m_leading)
        return;
    m_penAt = viewPos;
    m_predictor.add(viewPos, timeMs);
    m_restTimer.start();
}

void CanvasView::stopGuessing()
{
    m_leading = false;
    m_predictor.clear();
    m_restTimer.stop();
}

QPolygonF CanvasView::leadLine(double *width, QColor *colour) const
{
    if (!m_leading || !m_toolPressed || m_predictor.aheadMs() <= 0 || !tool())
        return {};
    const auto lead = tool()->strokeLead();
    if (!lead)
        return {};
    QPolygonF line { stageToView().map(lead->tip), m_penAt };
    line += m_predictor.guess();
    // Far behind (a smoothed line in a fast turn): a straight piece would lie.
    if (QLineF(line[0], line[1]).length() > 4 * StrokePredictor::kReach)
        return {};
    if (width)
        *width = std::max(1.0, lead->width * m_zoom);
    if (colour)
        *colour = lead->colour;
    return line;
}

// After the pen or mouse moved without anything else changing.
void CanvasView::repaintPointer()
{
    // A strip lights up what the pointer is over.
    if (isScrolled() && (m_strip->isOver(m_hoverView) || newPageButton().adjusted(-40, -40, 40, 40).contains(m_hoverView)))
        update();
    else
        repaintOverlay();
}

bool CanvasView::canSplitAround(const Layer *layer) const
{
    if (!layer || !(layer->isDrawingLayer() || layer->type == LayerType::Generator))
        return false;
    // Adjustment layers, composited parents and clip groups mix layers
    // together, so they cannot be split apart.
    if (layer->clipToBelow || layer->isClipBase())
        return false;
    // Check views (G123) are drawn in one picture: never split.
    if (m_doc->viewOptions().checkView != CheckView::None)
        return false;
    // A layer with a matte effect reads another layer: editing the matte (or
    // any layer) while another is current would leave the cached halves of
    // the split showing the old matte. Never split while such effects exist.
    if (m_doc->scene().root && treeReadsOtherLayers(*m_doc->scene().root))
        return false;
    for (const Layer *p = layer->parent; p; p = p->parent)
        if (p->rig || !directGroupBlend(*p) || isolatesChildBlends(*p) || p->hasActiveMask() || p->clipToBelow
            || p->isClipBase()
            || p->tint.isValid() || std::any_of(p->effects.begin(), p->effects.end(),
                [](const LayerEffect &e) { return e.enabled; }))
            return false;
    bool hasAdjustment = false;
    m_doc->scene().forEachLayer([&](Layer *l) {
        if (l->type == LayerType::Adjustment && l->visible)
            hasAdjustment = true;
    });
    if (hasAdjustment)
        return false;
    // The current layer and everything drawn after it are rendered on
    // transparent images and laid over the layers below with "source over".
    // A blend mode (Multiply, Screen...) there must blend with the layers
    // below instead, so the view cannot be split.
    auto blendsWithBackdrop = [](const Layer *l) {
        for (; l; l = l->parent)
            if (!directGroupBlend(*l))
                return true;
        return false;
    };
    bool reached = false;
    bool blocked = false;
    // `hidden`: an ancestor is invisible. Hidden layers draw nothing but must
    // still be walked so `reached` is set when the current layer is hidden.
    std::function<void(const Layer &, bool)> walk = [&](const Layer &parent, bool hidden) {
        for (auto it = parent.children.rbegin(); it != parent.children.rend() && !blocked; ++it) {
            const Layer &l = **it;
            if (l.isContainer()) {
                walk(l, hidden || !l.visible);
                continue;
            }
            if (&l == layer)
                reached = true;
            if (hidden || !l.visible)
                continue;
            if (reached && blendsWithBackdrop(&l))
                blocked = true;
        }
    };
    walk(*m_doc->scene().root, false);
    return !blocked;
}

Renderer::Options CanvasView::renderOptions() const
{
    const ViewOptions &view = m_doc->viewOptions();
    Renderer::Options base;
    base.drawBackground = false;
    base.showInvisible = view.showInvisibleStrokes;
    base.checkView = view.checkView;
    base.viewNode = view.viewNode;
    if (view.checkView == CheckView::Gap || view.checkView == CheckView::Fill
        || view.checkView == CheckView::Ink || view.checkView == CheckView::Paint) {
        base.applyEffects = false; // Check views show the art as drawn
        base.showInvisible = false;
    }
    if (view.lightTable) {
        base.focusLayer = m_doc->currentLayerUid();
        base.otherLayersOpacity = view.lightTableOpacity;
    }
    if (view.soloLayer && view.soloDim > 0) {
        base.lit = soloShows();
        base.unlitOpacity = view.soloDim;
    }
    if (view.showCurrentArtLayerOnly) {
        base.focusLayer = m_doc->currentLayerUid();
        base.focusArtLayer = m_doc->currentArtLayer();
    }
    std::tie(base.frameOverrideLayer, base.frameOverride) = shownOverride();
    return base;
}

std::pair<Uid, int> CanvasView::shownOverride() const
{
    if (m_overrideLayer)
        return { m_overrideLayer, m_overrideFrame };
    const auto pin = pinnedCel(tool());
    if (!pin.layer)
        return { 0, -1 };
    return { pin.layer, pin.frame };
}

void CanvasView::previewBlend(int index)
{
    const auto *current = m_doc->currentLayer();
    if (!current || index < 0 || index > int(BlendMode::PassThrough)
        || (index == int(BlendMode::PassThrough) && !current->isContainer())) {
        clearBlendPreview();
        return;
    }
    if (!m_blendPreview)
        m_blendPreview = fillops::snapshotScene(m_doc->scene());
    if (auto *layer = m_blendPreview->findLayer(current->uid)) {
        layer->blend = BlendMode(index);
        update();
    }
}

void CanvasView::clearBlendPreview()
{
    if (m_blendPreview) {
        m_blendPreview.reset();
        update();
    }
}

void CanvasView::setFrameOverride(Uid layer, int frame)
{
    if (layer == m_overrideLayer && frame == m_overrideFrame)
        return;
    const bool wasActive = m_overrideLayer != 0;
    m_overrideLayer = frame >= 0 ? layer : 0;
    m_overrideFrame = frame >= 0 ? frame : -1;
    if (wasActive && m_overrideLayer == 0)
        invalidate();
    update();
}

// The layers that are soloed, in the scene being drawn.
std::function<bool(const Layer &)> CanvasView::soloShows() const
{
    const ViewOptions &view = m_doc->viewOptions();
    if (!view.soloLayer)
        return {};
    const auto *preview = toolPreview(tool());
    const auto &scene = preview ? *preview : (m_blendPreview ? *m_blendPreview : m_doc->scene());
    QVector<const Layer *> solo;
    if (const Layer *l = scene.findLayer(view.soloLayer))
        solo.push_back(l);
    if (solo.isEmpty())
        return {};
    for (Uid uid : view.soloAlso) {
        if (const Layer *l = scene.findLayer(uid))
            solo.push_back(l);
    }
    return [solo](const Layer &l) {
        return std::any_of(
            solo.cbegin(), solo.cend(), [&l](const Layer *s) { return s->soloIncludes(&l); });
    };
}

// Hides the other layers, unless they are only dimmed (renderOptions).
std::function<bool(const Layer &)> CanvasView::soloFilter() const
{
    return m_doc->viewOptions().soloDim > 0 ? std::function<bool(const Layer &)>() : soloShows();
}

void CanvasView::cacheNodes(Renderer::Options &options) const
{
    if (m_doc->scene().nodes.isEmpty())
        return;
    m_nodeCache.setBudget(m_frameMemory / 2);
    options.nodeCache = &m_nodeCache;
    Document *doc = m_doc;
    options.layerStamp = [doc](Uid uid) { return doc->layerGeneration(uid); };
}

QImage CanvasView::renderDirect() const
{
    const qreal dpr = devicePixelRatioF();
    QImage img(QSize(int(width() * dpr), int(height() * dpr)), QImage::Format_ARGB32_Premultiplied);
    img.setDevicePixelRatio(dpr);
    img.fill(Theme::colors().pasteboard);
    const auto *take = performing(tool());
    const auto *preview = toolPreview(tool());
    const Scene &scene = preview ? *preview : (m_blendPreview ? *m_blendPreview : m_doc->scene());
    const int frame = take ? take->performanceFrame() : m_doc->currentFrame();
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::SmoothPixmapTransform, m_zoom < 2.0);
    p.setTransform(stageToView());
    paintPaper(p, scene, frame);
    Renderer::Options opt = renderOptions();
    opt.filter = soloFilter();
    Renderer::drawLayer(p, scene, *scene.root, frame, opt);
    return img;
}

namespace {
    std::atomic<bool> &verifyFlag()
    {
        static std::atomic<bool> flag { qEnvironmentVariableIntValue("WIDERPRO_VERIFY_CACHES")
            != 0 };
        return flag;
    }
    std::atomic<int> g_cacheMismatches { 0 };
} // namespace

void CanvasView::setCacheVerification(bool on)
{
    verifyFlag() = on;
}

int CanvasView::cacheMismatches()
{
    return g_cacheMismatches;
}

void CanvasView::verifyShown(const QImage &shown)
{
    // Onion skins sit under the layers above the current one in the split
    // view, so a direct render (all layers, no onion) cannot match: skip.
    if (m_doc->onionSkin().enabled || shown.isNull())
        return;
    const QImage direct = renderDirect();
    if (direct.size() != shown.size())
        return;
    int pixels = 0;
    int worst = 0;
    for (int y = 0; y < shown.height(); ++y) {
        const auto *a = reinterpret_cast<const QRgb *>(shown.constScanLine(y));
        const auto *b = reinterpret_cast<const QRgb *>(direct.constScanLine(y));
        for (int x = 0; x < shown.width(); ++x) {
            if (a[x] == b[x])
                continue;
            const int d = std::max({ std::abs(qRed(a[x]) - qRed(b[x])),
                std::abs(qGreen(a[x]) - qGreen(b[x])), std::abs(qBlue(a[x]) - qBlue(b[x])),
                std::abs(qAlpha(a[x]) - qAlpha(b[x])) });
            // Caches and bands round 8-bit channels slightly differently.
            if (d > 8) {
                ++pixels;
                worst = std::max(worst, d);
            }
        }
    }
    if (pixels > 0) {
        ++g_cacheMismatches;
        qWarning("WIDERPRO_VERIFY_CACHES: the canvas differs from a direct render at frame %d "
                 "(%d pixels, up to %d levels): a render cache bug, or a scene change that "
                 "missed a Document notification",
            m_doc->currentFrame() + 1, pixels, worst);
    }
}

void CanvasView::drawOnion(QPainter &p, const Scene &scene, int frame, const Layer *current) const
{
    const ViewOptions &view = m_doc->viewOptions();
    if (view.multiFrame && current) {
        // Every frame that is edited together shows, evenly and in its colours.
        OnionSkinSettings range;
        range.enabled = true;
        range.byDrawings = false;
        range.mode = OnionSkinSettings::Mode::Original;
        range.previous = view.multiBefore;
        range.next = view.multiAfter;
        range.previousOpacities = QVector<double>(range.previous, 0.6);
        range.nextOpacities = QVector<double>(range.next, 0.6);
        Renderer::drawOnionSkins(p, scene, *current, frame, range);
        return;
    }
    const OnionSkinSettings &onion = m_doc->onionSkin();
    if (!onion.enabled)
        return;
    if (onion.allLayers) {
        for (Layer *l : scene.drawingLayers())
            Renderer::drawOnionSkins(p, scene, *l, frame, onion);
    } else if (current) {
        Renderer::drawOnionSkins(p, scene, *current, frame, onion);
    }
}

QImage CanvasView::renderPreview(double scale) const
{
    const qreal dpr = devicePixelRatioF() * scale;
    QImage img(QSize(int(width() * dpr), int(height() * dpr)), QImage::Format_ARGB32_Premultiplied);
    img.setDevicePixelRatio(dpr);
    img.fill(Theme::colors().pasteboard);
    const auto *take = performing(tool());
    const auto *preview = toolPreview(tool());
    const Scene &scene = preview ? *preview : (m_blendPreview ? *m_blendPreview : m_doc->scene());
    const int frame = take ? take->performanceFrame() : m_doc->currentFrame();
    const QTransform xf = stageToView();
    const bool smooth = m_zoom < 2.0;
    auto prepare = [&](QPainter &p) {
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setRenderHint(QPainter::SmoothPixmapTransform, smooth);
        p.setTransform(xf);
    };
    Renderer::Options opt = renderOptions();
    opt.filter = soloFilter();
    if (&scene == &m_doc->scene())
        cacheNodes(opt);
    auto paint = [&](QPainter &p) {
        prepare(p);
        Renderer::drawLayer(p, scene, *scene.root, frame, opt);
    };
    {
        QPainter p(&img);
        prepare(p);
        paintPaper(p, scene, frame);
    }
    if (!Renderer::canRenderInBands(scene, opt)
        || !Renderer::renderInBands(img, scene, frame, paint, opt.filter)) {
        QPainter p(&img);
        paint(p);
    }
    QPainter p(&img);
    prepare(p);
    drawOnion(p, scene, frame, scene.findLayer(m_doc->currentLayerUid()));
    return img;
}

void CanvasView::renderScene()
{
    // Everything below is rendered with the current view.
    const bool viewChangedSinceLastRender = m_renderedXf != stageToView();
    m_renderedXf = stageToView();
    m_viewMoved = false;
    m_refineTimer.stop();
    const qreal dpr = devicePixelRatioF();
    const QSize px(int(width() * dpr), int(height() * dpr));
    auto ensure = [&](QImage &img) {
        // Every caller clears the image next. One still shared with the frame
        // cache or the presenter would first be copied just to be overwritten.
        if (img.size() != px || img.devicePixelRatio() != dpr || !img.isDetached()) {
            img = QImage(px, QImage::Format_ARGB32_Premultiplied);
            img.setDevicePixelRatio(dpr);
        }
    };

    const Scene &scene = m_doc->scene();
    const int frame = m_doc->currentFrame();
    const ViewOptions &view = m_doc->viewOptions();
    Layer *current = m_doc->currentLayer();
    const QRect part = std::exchange(m_dirtyRect, QRect());
    m_renderedAll = true;

    const Renderer::Options base = renderOptions();
    const std::function<bool(const Layer &)> soloFilter = this->soloFilter();

    auto begin = [&](QImage &img, QPainter &p) {
        p.begin(&img);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setRenderHint(QPainter::SmoothPixmapTransform, m_zoom < 2.0);
        p.setTransform(stageToView());
    };
    auto drawBackground = [&](QPainter &p) { paintPaper(p, scene, frame); };

    // Renders layers into `img`, across all cores when the layers allow it.
    const QTransform stageXf = stageToView();
    const bool smooth = m_zoom < 2.0;
    auto renderLayers = [&](QImage &img, const Renderer::Options &opt, bool background,
                            bool allowBands = true) {
        auto paint = [&](QPainter &p) {
            p.setRenderHint(QPainter::Antialiasing, true);
            p.setRenderHint(QPainter::SmoothPixmapTransform, smooth);
            p.setTransform(stageXf);
            Renderer::drawLayer(p, scene, *scene.root, frame, opt);
        };
        if (background) {
            // One convex polygon, painted unclipped: Qt's convex-polygon
            // rasteriser steps from the first visible row, so a band clip
            // would shift its edge antialiasing slightly.
            QPainter p(&img);
            p.setRenderHint(QPainter::Antialiasing, true);
            p.setTransform(stageXf);
            drawBackground(p);
        }
        static const bool serialOnly = qEnvironmentVariableIntValue("WIDERPRO_SERIAL_RENDER") != 0;
        if (allowBands && !serialOnly && Renderer::canRenderInBands(scene, opt)
            && Renderer::renderInBands(img, scene, frame, paint, opt.filter))
            return;
        QPainter p(&img);
        paint(p);
    };

    // Drawing changed one place: render just a window around it, with room for
    // what the effects there look at, and put the changed part into the cache.
    // Effects, masks and blend modes then cost by the size of that window, not
    // of the view.
    const bool sameCaches = !m_dirty && !viewChangedSinceLastRender && current && m_current.size() == px
        && m_current.devicePixelRatio() == dpr;
    const bool splitStays = m_split && m_splitLayer == (current ? current->uid : 0) && m_below.size() == px;
    if (sameCaches && !part.isEmpty() && (!m_split || splitStays)) {
        const QRect window = wholePixels(part.adjusted(-m_spill, -m_spill, m_spill, m_spill));
        const QPoint at(int(std::lround(window.x() * dpr)), int(std::lround(window.y() * dpr)));
        const QSize size(std::min(int(std::lround(window.width() * dpr)), px.width() - at.x()),
            std::min(int(std::lround(window.height() * dpr)), px.height() - at.y()));
        if (!size.isEmpty() && qint64(size.width()) * size.height() < qint64(px.width()) * px.height() * 3 / 4) {
            QImage piece(size, QImage::Format_ARGB32_Premultiplied);
            piece.setDevicePixelRatio(dpr);
            piece.fill(m_split ? QColor(Qt::transparent) : Theme::colors().pasteboard);
            const QTransform xf = stageToView() * QTransform::fromTranslate(-window.x(), -window.y());
            QPainter p(&piece);
            p.setRenderHint(QPainter::Antialiasing, true);
            p.setRenderHint(QPainter::SmoothPixmapTransform, m_zoom < 2.0);
            p.setTransform(xf);
            Renderer::Options opt = base;
            opt.filter = soloFilter;
            const bool behind = m_doc->onionSkin().behind;
            if (m_split) {
                if (behind)
                    drawOnion(p, scene, frame, current);
                if (current->isEffectivelyVisible())
                    Renderer::drawLayer(p, scene, *current, frame, opt);
                if (!behind)
                    drawOnion(p, scene, frame, current);
            } else {
                paintPaper(p, scene, frame);
                // Skins "behind" lie just under the current layer.
                if (behind && m_doc->onionSkin().enabled) {
                    const QVector<LayerRunCache::Leaf> leaves = m_runCache.leaves(*m_doc);
                    int cur = 0;
                    while (cur < leaves.size() && leaves[cur].layer != current)
                        ++cur;
                    QSet<const Layer *> over;
                    for (int i = cur; i < leaves.size(); ++i)
                        over.insert(leaves[i].layer);
                    Renderer::Options under = opt;
                    under.filter = [&](const Layer &l) { return !over.contains(&l) && (!soloFilter || soloFilter(l)); };
                    Renderer::drawLayer(p, scene, *scene.root, frame, under);
                    drawOnion(p, scene, frame, current);
                    under.filter = [&](const Layer &l) { return over.contains(&l) && (!soloFilter || soloFilter(l)); };
                    Renderer::drawLayer(p, scene, *scene.root, frame, under);
                } else {
                    Renderer::drawLayer(p, scene, *scene.root, frame, opt);
                    drawOnion(p, scene, frame, current);
                }
            }
            p.end();
            QPainter into(&m_current);
            into.setCompositionMode(QPainter::CompositionMode_Source);
            const QRect changed = part & window;
            into.drawImage(QRectF(changed), piece,
                QRectF((changed.x() - window.x()) * dpr, (changed.y() - window.y()) * dpr, changed.width() * dpr,
                    changed.height() * dpr));
            m_renderedAll = false;
            m_partPixels = qint64(size.width()) * size.height();
            m_dirtyCurrent = false;
            return;
        }
    }

    // Only the current layer changed: redraw just that layer, without walking
    // the scene. Equivalent to drawing it through the tree, since a split view
    // has no composited parent. A change scoped to the current layer can only
    // have changed its own blend mode, which would end the split (see
    // canSplitAround).
    m_partPixels = qint64(px.width()) * px.height();
    if (m_split && sameCaches && splitStays && current->blend == BlendMode::Normal && !current->clipToBelow
        && !current->isClipBase() && current->isEffectivelyVisible() && !m_doc->onionSkin().allLayers
        && !treeReadsOtherLayers(*scene.root)) {
        ensure(m_current);
        m_current.fill(Qt::transparent);
        QPainter p;
        begin(m_current, p);
        Renderer::Options opt = base;
        opt.filter = soloFilter;
        const bool behind = m_doc->onionSkin().behind;
        if (behind)
            drawOnion(p, scene, frame, current);
        Renderer::drawLayer(p, scene, *current, frame, opt);
        if (!behind)
            drawOnion(p, scene, frame, current);
        p.end();
        m_dirtyCurrent = false;
        return;
    }

    // A node graph puts the picture together itself and keeps its own.
    if (nodes::drawsThrough(scene, [&]() {
            Renderer::Options o = base;
            o.filter = soloFilter;
            return o;
        }())) {
        ensure(m_current);
        m_current.fill(Theme::colors().pasteboard);
        Renderer::Options opt = base;
        cacheNodes(opt);
        QPainter p;
        begin(m_current, p);
        drawBackground(p);
        const bool behind = m_doc->onionSkin().behind;
        if (behind)
            drawOnion(p, scene, frame, current);
        Renderer::drawLayer(p, scene, *scene.root, frame, opt);
        if (!behind)
            drawOnion(p, scene, frame, current);
        p.end();
        m_below = QImage();
        m_above = QImage();
        m_split = false;
        m_splitLayer = 0;
        m_dirty = m_dirtyCurrent = false;
        return;
    }

    // Leaf layers back to front, classified for the run cache.
    QVector<LayerRunCache::Leaf> leaves = m_runCache.leaves(*m_doc);
    // A pinned or flipped layer shows another cel than the run keys record.
    for (LayerRunCache::Leaf &leaf : leaves)
        if (base.frameOverrideLayer && leaf.layer->uid == base.frameOverrideLayer)
            leaf.cacheable = leaf.holdable = false;
    QHash<const Layer *, int> order;
    order.reserve(leaves.size());
    for (int i = 0; i < leaves.size(); ++i)
        order.insert(leaves[i].layer, i);
    const int cur = order.value(current, -1);
    auto rangeFilter = [&](auto pred) {
        return [pred, &order, soloFilter](const Layer &l) {
            if (soloFilter && !soloFilter(l))
                return false;
            return pred(order.value(&l, -1));
        };
    };
    // Runs of layers that are the same on every frame come from the run
    // cache; renderRange draws the others.
    auto renderRange = [&](QImage &img, int from, int to) {
        Renderer::Options opt = base;
        opt.filter = rangeFilter([from, to](int i) { return i >= from && i < to; });
        // A few layers: not worth dispatching bands (each walks the scene).
        renderLayers(img, opt, false, to - from >= 8);
    };
    const quint64 viewKey = qHashMulti(size_t(0), stageXf.m11(), stageXf.m12(), stageXf.m21(),
        stageXf.m22(), stageXf.dx(), stageXf.dy(), px.width(), px.height(), dpr, smooth,
        base.showInvisible, base.focusLayer, base.otherLayersOpacity,
        base.focusArtLayer ? int(*base.focusArtLayer) : -1, view.soloLayer,
        qHashRange(view.soloAlso.cbegin(), view.soloAlso.cend()), view.soloDim,
        int(view.checkView));
    auto paintBackground = [&](QImage &img) {
        QPainter p(&img); // Unclipped, before any band (see renderLayers)
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setTransform(stageXf);
        drawBackground(p);
    };

    const bool split = canSplitAround(current) && !m_doc->onionSkin().allLayers;
    if (!split) {
        // One picture. Live layers are drawn over everything below them, so
        // blend modes and adjustment layers see the right backdrop; the
        // current layer stays live (it is being edited).
        ensure(m_current);
        m_current.fill(Theme::colors().pasteboard);
        paintBackground(m_current);
        QVector<LayerRunCache::Leaf> live = leaves;
        if (cur >= 0)
            live[cur].cacheable = false;
        m_runCache.beginPass();
        // Skins "behind" go in before the current layer, otherwise over everything.
        const int under = m_doc->onionSkin().behind && cur >= 0 ? cur : int(live.size());
        m_runCache.compose(m_current, live, 0, under, viewKey, renderRange);
        {
            QPainter p;
            begin(m_current, p);
            drawOnion(p, scene, frame, current);
        }
        if (under < live.size())
            m_runCache.compose(m_current, live, under, int(live.size()), viewKey, renderRange);
        m_below = QImage();
        m_above = QImage();
        m_split = false;
        m_splitLayer = 0;
        m_dirty = m_dirtyCurrent = false;
        return;
    }

    const bool all = m_dirty || viewChangedSinceLastRender || !m_split
        || m_splitLayer != current->uid || m_below.size() != px;
    if (all) {
        m_runCache.beginPass();

        ensure(m_below);
        m_below.fill(Theme::colors().pasteboard);
        paintBackground(m_below);
        m_runCache.compose(m_below, leaves, 0, cur, viewKey, renderRange);

        ensure(m_above);
        m_above.fill(Qt::transparent);
        m_runCache.compose(m_above, leaves, cur + 1, int(leaves.size()), viewKey, renderRange);
    }
    ensure(m_current);
    m_current.fill(Qt::transparent);
    {
        QPainter p;
        begin(m_current, p);
        Renderer::Options opt = base;
        opt.filter = rangeFilter([cur](int i) { return i == cur; });
        const bool behind = m_doc->onionSkin().behind;
        if (behind)
            drawOnion(p, scene, frame, current);
        Renderer::drawLayer(p, scene, *scene.root, frame, opt);
        if (!behind)
            drawOnion(p, scene, frame, current);
        p.end();
    }
    m_split = true;
    m_splitLayer = current->uid;
    m_dirty = m_dirtyCurrent = false;
}

void CanvasView::paintCameraFrame(QPainter &p)
{
    if (isScrolled())
        return; // The strip is the page: nothing outside of it to shade
    const Scene &scene = m_doc->scene();
    const auto *take = performing(tool());
    const int frame = take ? take->performanceFrame() : m_doc->currentFrame();
    const ViewOptions &view = m_doc->viewOptions();
    const QTransform camToView = scene.cameraMatrixAt(frame) * stageToView();
    const QPolygonF cam = camToView.map(QPolygonF(scene.cameraRect()));

    if (view.showCameraMask) {
        QPainterPath outside;
        outside.addRect(rect());
        QPainterPath inside;
        inside.addPolygon(cam);
        inside.closeSubpath();
        QColor mask = Theme::colors().pasteboard;
        mask.setAlpha(150);
        p.fillPath(outside.subtracted(inside), mask);
    }
    QPen border(Theme::colors().dark ? QColor(255, 255, 255, 90) : QColor(0, 0, 0, 110), 1);
    border.setCosmetic(true);
    p.setPen(border);
    p.setBrush(Qt::NoBrush);
    p.drawPolygon(cam);
    paintCameraPath(*this, p);

    if (view.showSafeAreas) {
        QPen safe(QColor(80, 160, 255, 140), 1, Qt::DashLine);
        safe.setCosmetic(true);
        p.setPen(safe);
        const QRectF r = scene.cameraRect();
        for (double f : { 0.9, 0.8 }) {
            const QRectF a(r.center() - QPointF(r.width() * f / 2, r.height() * f / 2),
                QSizeF(r.width() * f, r.height() * f));
            p.drawPolygon(camToView.map(QPolygonF(a)));
        }
        p.drawLine(camToView.map(QLineF(r.center() - QPointF(12, 0), r.center() + QPointF(12, 0))));
        p.drawLine(camToView.map(QLineF(r.center() - QPointF(0, 12), r.center() + QPointF(0, 12))));
    }
}

void CanvasView::paintGrid(QPainter &p)
{
    const ViewOptions &view = m_doc->viewOptions();
    if (!view.showGrid)
        return;
    const Scene &scene = m_doc->scene();
    const QTransform s2v = stageToView();
    QColor c = Theme::colors().accent;
    c.setAlpha(55);
    QPen pen(c, 1);
    pen.setCosmetic(true);
    p.setPen(pen);

    if (view.gridType == ViewOptions::GridType::Square) {
        const double spacing = std::max(2.0, view.gridSpacing);
        if (spacing * m_zoom < 4)
            return;
        const QRectF visible = viewToStage().mapRect(QRectF(rect()));
        const double x0 = std::floor(visible.left() / spacing) * spacing;
        const double y0 = std::floor(visible.top() / spacing) * spacing;
        for (double x = x0; x <= visible.right(); x += spacing)
            p.drawLine(s2v.map(QLineF(x, visible.top(), x, visible.bottom())));
        for (double y = y0; y <= visible.bottom(); y += spacing)
            p.drawLine(s2v.map(QLineF(visible.left(), y, visible.right(), y)));
        return;
    }
    // Field chart: the camera width spans `fields` fields; 4:3 field cells.
    const int fields = view.gridType == ViewOptions::GridType::Field12 ? 12 : 16;
    const double stepX = scene.width / double(fields);
    const double stepY = stepX * 0.75;
    for (int i = -fields; i <= fields; ++i) {
        const double x = i * stepX / 2.0;
        p.drawLine(s2v.map(QLineF(x, -scene.height, x, scene.height)));
        const double y = i * stepY / 2.0;
        p.drawLine(s2v.map(QLineF(-scene.width, y, scene.width, y)));
    }
    QPen axis(QColor(255, 80, 80, 140), 1);
    axis.setCosmetic(true);
    p.setPen(axis);
    p.drawLine(s2v.map(QLineF(-scene.width, 0, scene.width, 0)));
    p.drawLine(s2v.map(QLineF(0, -scene.height, 0, scene.height)));
}

namespace {
    // Reuse one whole picture across a hold. Delegate time-dependency checks
    // to the existing run classifier but compare exposure names exactly. A
    // change notification already drops all stored pictures.
    bool sameExposure(const Document &doc, LayerRunCache &runs, int oldFrame)
    {
        const int frame = doc.currentFrame();
        const auto &scene = doc.scene();
        if (doc.onionSkin().enabled || !LayerRunCache::isEnabled()
            || scene.cameraMatrixAt(frame) != scene.cameraMatrixAt(oldFrame))
            return false;
        for (const auto &leaf : runs.leaves(doc)) {
            const auto *l = leaf.layer;
            if (!leaf.holdable || l->type != LayerType::Drawing || l->hasActiveMask()
                || l->drawingNameAt(l->sourceFrame(frame))
                    != l->drawingNameAt(l->sourceFrame(oldFrame)))
                return false;
        }
        return true;
    }
}

void CanvasView::paintEvent(QPaintEvent *event)
{
    // Tool and blend previews draw a private scene, outside every cache.
    const bool scenePreview = toolPreview(tool()) || m_blendPreview;
    // A pinned or flipped cel goes through the normal caches, which are redone
    // when it changes. Its pictures stay out of the frame cache.
    const std::pair<Uid, int> override = shownOverride();
    if (!scenePreview && override != m_renderedOverride) {
        m_renderedOverride = override;
        m_dirty = true;
    }
    const bool overridden = override.first != 0;
    // While the view moves, show the cached images moved along with it
    // (instant on any scene) and render properly once it rests.
    const bool preview
        = !scenePreview && m_viewMoved && !m_dirty && !m_dirtyCurrent && !m_current.isNull();
    // A frame shown before, with nothing changed since: one blit. The split
    // caches stay outdated (m_dirty stays set) until a real render.
    if (!m_frames.isEmpty() && machine::isLow())
        clearFrameCache();
    QImage held;
    const QImage *cachedFrame = nullptr;
    if (!preview && !scenePreview && !overridden && m_dirty && !m_dirtyCurrent
        && frameCacheFlag()) {
        const qreal dpr = devicePixelRatioF();
        int frame = m_doc->currentFrame();
        static const bool reuseHolds = !qEnvironmentVariableIntValue("WIDERPRO_NO_HOLD_REUSE");
        if (reuseHolds && !m_frames.contains(frame) && !m_frames.isEmpty()
            && sameExposure(*m_doc, m_runCache, m_frames.lastUsed()))
            frame = m_frames.lastUsed();
        if (m_frames.contains(frame) && m_frames.dprOf(frame) == dpr
            && m_frames.sizeOf(frame) == QSize(int(width() * dpr), int(height() * dpr))) {
            held = m_frames.picture(frame);
            cachedFrame = &held;
        }
    }
    // Playing too slowly for the frame rate: frames that are not held yet are
    // made at half size, a quarter of the work. Held ones stay sharp.
    m_halfPlay = m_playing && !cachedFrame && !preview && !scenePreview
        && m_fullMs > 1000.0 / std::max(1.0, m_doc->scene().fps)
        && Preferences::instance()->value(QStringLiteral("playback/halfWhenSlow"), true).toBool();
    const bool draft = (m_draft || m_halfPlay) && !preview && !scenePreview;
    if (!cachedFrame && !preview && !scenePreview && !draft
        && (m_dirty || m_dirtyCurrent || m_viewMoved || m_current.isNull())) {
        const bool newFrame = m_frameChanged;
        QElapsedTimer took;
        took.start();
        renderScene();
        if (m_renderedAll)
            m_fullMs = took.nsecsElapsed() / 1e6;
        // Everything was redrawn although only a part was asked for (a cel got
        // pinned, say): show the rest too.
        if (m_renderedAll && !event->region().contains(rect()))
            update();
        if (newFrame && !overridden)
            storeFrame(m_doc->currentFrame());
    }
    m_frameChanged = false;
    if (m_playing)
        prefetch();

    if (verifyFlag() && !preview && !scenePreview && !draft) {
        if (cachedFrame) {
            verifyShown(*cachedFrame);
        } else if (m_below.isNull()) {
            verifyShown(m_current);
        } else {
            QImage shown = m_below.copy();
            QPainter c(&shown);
            c.drawImage(QPointF(0, 0), m_current);
            if (!m_above.isNull())
                c.drawImage(QPointF(0, 0), m_above);
            c.end();
            verifyShown(shown);
        }
    }

    // The widget keeps input, guides, selection and tool overlays. The sibling
    // scene graph presents the same split planes, including onion skins. Widget
    // grabs and redirected painters still need the complete CPU picture.
    QList<QImage> planes;
    if (scenePreview) {
        planes << renderPreview();
    } else if (draft) {
        planes << renderPreview(0.5); // A quarter of the pixels
    } else if (cachedFrame) {
        planes << *cachedFrame;
    } else {
        if (!m_below.isNull())
            planes << m_below;
        planes << m_current;
        if (!m_above.isNull())
            planes << m_above;
    }
    const auto transform = preview ? m_renderedXf.inverted() * stageToView() : QTransform();
    auto *surface = dynamic_cast<gpu::Presentation *>(parentWidget());
    const auto clear = Theme::colors().pasteboard;
    QPoint offset;
    // While a strip scrolls, pictures of the pages fill what comes into view.
    const bool strip = preview && m_pages->isStrip();
    const bool presented = surface && !strip && !draft && !sharedPainter() && isVisible()
        && backingStore() && redirected(&offset) == backingStore()->paintDevice()
        && surface->present(planes, transform, clear, preview);
    QPainter p(this);
    if (!presented) {
        if (preview) {
            p.fillRect(rect(), clear);
            p.save();
            if (strip) {
                p.setTransform(stageToView());
                m_pages->paint(p, viewToStage().mapRect(QRectF(rect())), m_zoom * devicePixelRatioF(), true);
            }
            p.setRenderHint(QPainter::SmoothPixmapTransform, !strip);
            p.setTransform(transform);
        }
        for (const auto &plane : std::as_const(planes))
            p.drawImage(QPointF(), plane);
        if (preview)
            p.restore();
    }
    p.setRenderHint(QPainter::Antialiasing, true);
    if (m_flip.active)
        paintFlip(p);
    paintCameraFrame(p);
    paintGrid(p);
    paintNewPageButton(p);
    if (isScrolled())
        m_strip->paint(p, m_hoverView, m_hovering);

    const Scene &scene = m_doc->scene();
    if (m_doc->viewOptions().showGuides && !scene.guides.isEmpty())
        guides::paint(p, guides::forLayer(scene.guides, m_doc->currentLayer()), stageToView(), QRectF(rect()),
            tool() && tool()->id() == QLatin1String("guide"));

    p.save();
    p.setTransform(stageToView());
    references::paint(p, *m_doc);
    p.restore();
    paintSelection(p);

    if (Tool *t = m_overrideLayer ? nullptr : tool()) {
        p.save();
        t->paintOverlay(p, *this);
        p.restore();
        double width = 0;
        QColor colour;
        if (const QPolygonF lead = leadLine(&width, &colour); !lead.isEmpty()) {
            m_overlayRect |= lead.boundingRect().adjusted(-width, -width, width, width).toAlignedRect();
            p.save();
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(colour, width, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p.drawPolyline(lead);
            p.restore();
        }
        const double size = t->brushCursorSize();
        if (m_hovering && size > 0 && m_nav == Nav::None) {
            const double r = std::max(1.5, size * m_zoom / 2.0);
            const double squash = std::clamp(t->brushCursorRoundness(), 0.05, 1.0);
            // Remembered, so that it is taken away again when the pointer moves.
            m_overlayRect |= cursorArea().toAlignedRect();
            brushcursor::paint(p, m_hoverView, r, squash, t->brushCursorAngle());
        }
    }
}

bool CanvasView::startFlip(const FlipSettings &settings)
{
    stopFlip();
    const Layer *l = m_doc->currentLayer();
    if (!l || !l->isDrawingLayer())
        return false;
    const QVector<int> frames = flipFrames(*l, m_doc->currentFrame(), settings);
    if (frames.isEmpty())
        return false;
    m_flip = FlipState();
    m_flip.active = true;
    m_flip.layer = l->uid;
    m_flip.settings = settings;
    m_flip.frames = frames;
    const int cur = rollFrame(*l, m_doc->currentFrame(), 0, MarkFilter::All);
    m_flip.index = std::max(0, int(frames.indexOf(cur)));
    m_flipTimer.start(std::max(1, int(1000.0 / std::max(0.5, settings.fps))));
    emit flipChanged(true);
    update();
    return true;
}

bool CanvasView::startRoll(MarkFilter filter)
{
    stopFlip();
    const Layer *l = m_doc->currentLayer();
    if (!l || !l->isDrawingLayer())
        return false;
    const int f = m_doc->currentFrame();
    m_flip = FlipState();
    m_flip.active = true;
    m_flip.roll = true;
    m_flip.layer = l->uid;
    m_flip.settings.filter = filter;
    // The list is [previous, current, next] when they exist.
    for (int off : { -1, 0, 1 }) {
        const int fr = rollFrame(*l, f, off, off == 0 ? MarkFilter::All : filter);
        if (fr >= 0)
            m_flip.frames.push_back(fr);
    }
    if (m_flip.frames.isEmpty()) {
        m_flip.active = false;
        return false;
    }
    m_flip.index = std::max(0, int(m_flip.frames.indexOf(rollFrame(*l, f, 0, MarkFilter::All))));
    emit flipChanged(true);
    update();
    return true;
}

void CanvasView::stopFlip()
{
    if (!m_flip.active)
        return;
    m_flipTimer.stop();
    m_flip = FlipState();
    emit flipChanged(false);
    update();
}

int CanvasView::flipShownFrame() const
{
    if (!m_flip.active || m_flip.index < 0 || m_flip.index >= m_flip.frames.size())
        return -1;
    return m_flip.frames[m_flip.index];
}

void CanvasView::flipSetIndex(int index)
{
    if (!m_flip.active || m_flip.frames.isEmpty())
        return;
    m_flip.index = std::clamp(index, 0, int(m_flip.frames.size()) - 1);
    update();
}

void CanvasView::flipAdvance(int delta)
{
    if (!m_flip.active || m_flip.frames.isEmpty())
        return;
    const int n = int(m_flip.frames.size());
    int i = m_flip.index + delta * m_flip.direction;
    if (i >= n || i < 0) {
        if (m_flip.settings.pingPong && n > 1) {
            m_flip.direction = -m_flip.direction;
            i = std::clamp(m_flip.index + delta * m_flip.direction, 0, n - 1);
        } else if (m_flip.settings.loop || m_flip.roll) {
            i = ((i % n) + n) % n;
        } else {
            stopFlip();
            return;
        }
    }
    m_flip.index = i;
    update();
}

void CanvasView::setRollOffset(int offset)
{
    if (!m_flip.active)
        return;
    const Layer *l = m_doc->scene().findLayer(m_flip.layer);
    if (!l)
        return;
    const int fr = rollFrame(*l, m_doc->currentFrame(), std::clamp(offset, -1, 1),
        offset == 0 ? MarkFilter::All : m_flip.settings.filter);
    const int idx = int(m_flip.frames.indexOf(fr));
    if (idx >= 0) {
        m_flip.index = idx;
        update();
    }
}

void CanvasView::paintFlip(QPainter &p)
{
    const int shown = flipShownFrame();
    const Layer *l = m_doc->scene().findLayer(m_flip.layer);
    if (shown < 0 || !l)
        return;
    const Drawing *d = l->drawingAt(shown);
    const Scene &scene = m_doc->scene();
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setTransform(stageToView());
    // Paper: the camera area, opaque, hides the rest of the scene.
    const QPolygonF cam = scene.cameraMatrixAt(m_doc->currentFrame()).map(QPolygonF(scene.cameraRect()));
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(252, 252, 248));
    p.drawPolygon(cam);
    if (d) {
        p.setTransform(l->worldTransform(m_doc->currentFrame()) * stageToView());
        Renderer::drawCel(p, *l, *d, scene.palettes, DrawingStyle {}, false, true);
    }
    p.restore();
    p.save();
    p.setPen(QColor(40, 40, 40));
    p.setBrush(QColor(255, 255, 255, 220));
    const QString label = QStringLiteral("%1  %2/%3")
                              .arg(m_flip.roll ? tr("Roll") : tr("Flip"))
                              .arg(m_flip.index + 1)
                              .arg(m_flip.frames.size());
    const QRect box(10, 10, p.fontMetrics().horizontalAdvance(label) + 14, 22);
    p.drawRoundedRect(box, 4, 4);
    p.drawText(box, Qt::AlignCenter, label + (d ? QStringLiteral("  ") + d->name : QString()));
    p.restore();
}

void CanvasView::paintSelection(QPainter &p)
{
    if (m_antsStage.isEmpty())
        return;
    const QTransform xf = stageToView();
    if (xf != m_antsXf || m_antsView.isEmpty()) {
        m_antsView = xf.map(m_antsStage);
        m_antsXf = xf;
    }
    p.save();
    p.setRenderHint(QPainter::Antialiasing, false);
    p.setBrush(Qt::NoBrush);
    // Dark under light dashes: readable on both dark and light art.
    p.setPen(QPen(QColor(0, 0, 0, 220), 1.0));
    p.drawPath(m_antsView);
    QPen dash(QColor(255, 255, 255, 235), 1.0, Qt::CustomDashLine);
    dash.setDashPattern({ 4.0, 4.0 });
    p.setPen(dash);
    p.drawPath(m_antsView);
    p.restore();
}

void CanvasView::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    if (!m_initialView && width() > 50) {
        m_initialView = true;
        resetView();
    } else if (m_fitted && event->size() != m_lastSize) {
        // Panels open and close beside the canvas: a page that filled it keeps
        // filling it. A place the user went to stays in the middle anyway.
        fitCamera();
    }
    // Hidden widgets (grab(), offscreen export) can receive repeated resize
    // events with an unchanged size; only a real size change drops the caches.
    // (Qt sends those with an invalid oldSize(), so compare with our own.)
    if (event->size() != m_lastSize) {
        m_lastSize = event->size();
        invalidate();
    }
}

// ---------------------------------------------------------------------------
// Input

ToolEvent CanvasView::makeEvent(const QPointF &viewPos, Qt::MouseButton button,
    Qt::MouseButtons buttons, Qt::KeyboardModifiers mods) const
{
    ToolEvent e;
    e.viewPos = viewPos;
    e.stagePos = mapToStage(viewPos);
    e.button = button;
    e.buttons = buttons;
    e.modifiers = mods & ~m_eaten;
    e.timestampMs = QDateTime::currentMSecsSinceEpoch();
    if (m_fingerPressure >= 0) {
        e.rawPressure = float(m_fingerPressure);
        e.pressure = float(Preferences::instance()->mapPressure(m_fingerPressure));
    }
    return e;
}

namespace {
// Mouse events carry the same pen fields as tablet events: no pressure
// (full), no tilt, and the event's own timestamp.
ToolEvent stamped(ToolEvent e, const QInputEvent *event)
{
    if (event->timestamp() != 0)
        e.timestampMs = qint64(event->timestamp());
    return e;
}
} // namespace

void CanvasView::setHover(const QPointF &viewPos)
{
    m_hoverView = viewPos;
    m_hoverStage = mapToStage(viewPos);
    m_hovering = true;
    emit hoverPositionChanged(m_hoverStage);
}

bool CanvasView::startNavigation(
    const QPointF &pos, Qt::MouseButton button, Qt::KeyboardModifiers mods)
{
    m_eaten = {};
    // One of Shift, Ctrl, Alt or Space held: what the user set for this tool.
    QString held;
    const int single = m_spaceDown ? (mods & Qt::ControlModifier ? -1 : int(modkeys::Key::Space))
                                   : modkeys::singleKey(mods);
    if (button == Qt::LeftButton && single >= 0 && tool())
        held = modkeys::action(tool()->id(), modkeys::Key(single));
    if (!held.isEmpty() && held != QLatin1String("own")) {
        const auto eat = [&] {
            m_eaten = mods & (Qt::ShiftModifier | Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier);
        };
        if (held.startsWith(QLatin1String("use:"))) {
            const QString id = held.mid(4);
            eat();
            if (m_tools && m_tools->tool(id) && tool()->id() != id) {
                m_borrowedFrom = tool()->id();
                m_tools->setCurrentTool(id);
            }
            return false; // The stroke goes to the borrowed tool
        }
        if (held == QLatin1String("nothing")) {
            eat();
            return false;
        }
    }
    Nav nav = Nav::None;
    if (button == Qt::MiddleButton || held == QLatin1String("pan"))
        nav = Nav::Pan;
    else if (held == QLatin1String("rotate"))
        nav = Nav::Rotate;
    else if (held == QLatin1String("zoom"))
        nav = Nav::Zoom;
    else if (held == QLatin1String("size") && tool()->hasBrushSize()) {
        nav = Nav::Size;
        m_navSizeStart = tool()->brushSize();
    } else if (button == Qt::LeftButton && (mods & Qt::ControlModifier) && (mods & Qt::AltModifier))
        nav = Nav::Rotate;
    else if (button == Qt::LeftButton && m_spaceDown && (mods & Qt::ControlModifier))
        nav = Nav::Zoom;
    if (nav == Nav::None)
        return false;
    m_nav = nav;
    m_navStart = pos;
    m_navPanStart = m_pan;
    m_navRotationStart = m_rotation;
    m_navZoomStart = m_zoom;
    const QPointF c(width() / 2.0, height() / 2.0);
    m_navAngleStart = QLineF(c, pos).angle();
    updateCursor();
    return true;
}

void CanvasView::mousePressEvent(QMouseEvent *event)
{
    setFocus(Qt::MouseFocusReason);
    if (event->source() != Qt::MouseEventNotSynthesized && m_tabletDown)
        return; // Tablet already handled it
    const QPointF pos = event->position();
    setHover(pos);
    if (m_flip.active) {
        // Hold and drag to scrub through the flip's drawings; tools do not draw.
        m_flip.scrubbing = true;
        m_flip.scrubStartX = pos.x();
        m_flip.scrubStartIndex = m_flip.index;
        return;
    }
    if (startNavigation(pos, event->button(), event->modifiers()))
        return;
    if (event->button() == Qt::LeftButton && enterPage(pos))
        return;
    if (Tool *t = tool()) {
        m_toolPressed = true;
        m_leading = false; // A mouse has nothing to lead
        wp::agent::Journal::dispatch(t, &Tool::press, stamped(makeEvent(pos, event->button(), event->buttons(), event->modifiers()), event));
    }
}

void CanvasView::mouseMoveEvent(QMouseEvent *event)
{
    if (event->source() != Qt::MouseEventNotSynthesized && m_tabletDown)
        return;
    const QPointF pos = event->position();
    if (m_flip.active && m_flip.scrubbing) {
        flipSetIndex(m_flip.scrubStartIndex + int(std::floor((pos.x() - m_flip.scrubStartX) / 24.0)));
        return;
    }
    if (m_strip->isDragging()) {
        setHover(pos);
        m_strip->move(pos);
        return;
    }
    switch (m_nav) {
    case Nav::Pan:
        m_pan = m_navPanStart + (pos - m_navStart);
        viewMoved();
        emit viewChanged();
        return;
    case Nav::Rotate: {
        const QPointF c(width() / 2.0, height() / 2.0);
        const double angle = QLineF(c, pos).angle();
        setRotation(m_navRotationStart - (angle - m_navAngleStart));
        return;
    }
    case Nav::Zoom: {
        const double factor = std::pow(1.01, -(pos.y() - m_navStart.y()));
        setZoomAt(m_navZoomStart * factor, m_navStart);
        return;
    }
    case Nav::Size:
        // The outline stays where the drag began.
        if (Tool *t = tool())
            t->setBrushSize(std::clamp(m_navSizeStart + (pos.x() - m_navStart.x()) / viewScale(), 1.0,
                t->brushSizeMaximum()));
        update();
        return;
    case Nav::None:
        break;
    }
    setHover(pos);
    if (isScrolled() && !m_toolPressed) {
        const bool over = m_strip->isOver(pos);
        if (over)
            setCursor(m_strip->grip().contains(pos) ? Qt::SizeVerCursor : Qt::ArrowCursor);
        if (std::exchange(m_overStrip, over) && !over)
            updateCursor();
        if (over) {
            update();
            return;
        }
    }
    if (Tool *t = tool()) {
        const ToolEvent e = stamped(
            makeEvent(pos, Qt::NoButton, event->buttons(), event->modifiers()), event);
        if (m_toolPressed)
            wp::agent::Journal::dispatch(t, &Tool::move, e);
        else
            t->hover(e);
    }
    repaintPointer();
}

void CanvasView::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->source() != Qt::MouseEventNotSynthesized && m_tabletDown)
        return;
    if (m_flip.scrubbing) {
        m_flip.scrubbing = false;
        return;
    }
    if (m_strip->isDragging()) {
        m_strip->release();
        return;
    }
    if (m_nav != Nav::None) {
        m_nav = Nav::None;
        updateCursor();
        if (m_viewMoved)
            invalidate(); // The gesture is over: render properly now
        return;
    }
    if (m_toolPressed) {
        m_toolPressed = false;
        update();
        if (Tool *t = tool())
            wp::agent::Journal::dispatch(t, &Tool::release, stamped(makeEvent(event->position(), event->button(), event->buttons(),
                                   event->modifiers()),
                event));
    }
    restoreTool();
}

void CanvasView::mouseDoubleClickEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton && symbolDoubleClick(event->position()))
        return;
    if (Tool *t = tool())
        wp::agent::Journal::dispatch(t, &Tool::doubleClick, stamped(
            makeEvent(event->position(), event->button(), event->buttons(), event->modifiers()),
            event));
}

bool CanvasView::penButtonPress(const QTabletEvent &event, const QPointF &pos, Qt::MouseButton &button)
{
    using penbuttons::Action;
    using penbuttons::Part;
    std::optional<Part> part;
    if (event.button() == Qt::RightButton || (event.buttons() & Qt::RightButton))
        part = Part::Lower;
    else if (event.button() == Qt::MiddleButton || (event.buttons() & Qt::MiddleButton))
        part = Part::Upper;
    else if (event.pointerType() == QPointingDevice::PointerType::Eraser)
        part = Part::EraserEnd;
    if (!part)
        return false;
    const auto borrow = [this](const QString &id) {
        if (m_tools && tool() && tool()->id() != id && m_tools->tool(id)) {
            m_borrowedFrom = tool()->id();
            m_tools->setCurrentTool(id);
        }
        return false; // The stroke goes to the borrowed tool
    };
    switch (penbuttons::action(*part)) {
    case Action::RightClick:
        button = Qt::RightButton;
        return false;
    case Action::Eraser:
        button = Qt::LeftButton;
        return borrow(QStringLiteral("eraser"));
    case Action::PickColour:
        button = Qt::LeftButton;
        return borrow(QStringLiteral("dropper"));
    case Action::Pan:
        startNavigation(pos, Qt::MiddleButton, {});
        return true;
    case Action::Undo:
        m_doc->undoStack()->undo();
        break;
    case Action::Nothing:
        break;
    }
    m_penSwallow = true;
    return true;
}

void CanvasView::restoreTool()
{
    m_eaten = {};
    if (m_borrowedFrom.isEmpty())
        return;
    const QString id = std::exchange(m_borrowedFrom, QString());
    if (m_tools)
        m_tools->setCurrentTool(id);
}

// A double click goes into the symbol under the pen, or back out beside it. With
// a drawing tool only when the instance is the current layer: it cannot be
// drawn on, so nothing else is meant.
bool CanvasView::symbolDoubleClick(const QPointF &view)
{
    SymbolEditing &editing = SymbolEditing::of(*m_doc);
    const Tool *t = tool();
    const bool picking = !t || t->category() == Tool::Category::Selection;
    const Layer *current = m_doc->currentLayer();
    const Uid hit = editing.instanceAt(viewToStage().map(view));
    if (hit && (picking || (current && current->uid == hit))) {
        m_toolPressed = false;
        return editing.enter(hit);
    }
    if (!hit && picking && m_doc->scene().symbol) {
        m_toolPressed = false;
        return editing.leave();
    }
    return false;
}

void CanvasView::tabletEvent(QTabletEvent *event)
{
    Preferences *prefs = Preferences::instance();
    m_touch->penSeen(); // The hand that rests beside it is not a finger
    if (const QPointingDevice *device = event->pointingDevice())
        prefs->setPenDevice(device->name());
    // Where the tip is on a screen tablet that is not quite exact.
    const QPointF pos = event->position() + prefs->penOffset();
    if (m_flip.active) {
        // A pen drag scrubs the flip like the mouse does.
        event->accept();
        if (event->type() == QEvent::TabletPress) {
            m_flip.scrubbing = true;
            m_flip.scrubStartX = pos.x();
            m_flip.scrubStartIndex = m_flip.index;
        } else if (event->type() == QEvent::TabletMove && m_flip.scrubbing) {
            flipSetIndex(m_flip.scrubStartIndex
                + int(std::floor((pos.x() - m_flip.scrubStartX) / 24.0)));
        } else if (event->type() == QEvent::TabletRelease) {
            m_flip.scrubbing = false;
        }
        return;
    }
    ToolEvent e = makeEvent(pos, event->button(), event->buttons(), event->modifiers());
    applyTabletToToolEvent(e, *event, Preferences::instance()->mapPressure(event->pressure()));

    switch (event->type()) {
    case QEvent::TabletPress:
        event->accept();
        setFocus(Qt::MouseFocusReason);
        m_tabletDown = true;
        setHover(pos);
        m_penSwallow = false;
        if (penButtonPress(*event, pos, e.button))
            return;
        if (startNavigation(pos, e.button, event->modifiers()))
            return;
        e.modifiers &= ~m_eaten;
        if (e.button == Qt::LeftButton && enterPage(pos))
            return;
        e.stagePos = mapToStage(pos); // It may be another page now
        if (Tool *t = tool()) {
            m_toolPressed = true;
            m_leading = true;
            m_predictor.begin(Preferences::instance()->value(QStringLiteral("pen/predictMs"), 8).toInt());
            followPen(pos, e.timestampMs);
            wp::agent::Journal::dispatch(t, &Tool::press, e);
        }
        return;
    case QEvent::TabletMove:
        event->accept();
        if (m_penSwallow)
            return;
        if (m_strip->isDragging()) {
            setHover(pos);
            m_strip->move(pos);
            return;
        }
        if (m_nav != Nav::None) {
            QMouseEvent fake(QEvent::MouseMove, pos, event->globalPosition(), Qt::NoButton,
                event->buttons(), event->modifiers());
            const bool wasDown = m_tabletDown;
            m_tabletDown = false;
            mouseMoveEvent(&fake);
            m_tabletDown = wasDown;
            return;
        }
        setHover(pos);
        if (Tool *t = tool()) {
            if (m_toolPressed) {
                followPen(pos, e.timestampMs);
                wp::agent::Journal::dispatch(t, &Tool::move, e);
            } else {
                t->hover(e);
            }
        }
        repaintPointer();
        return;
    case QEvent::TabletRelease:
        event->accept();
        m_tabletDown = false;
        stopGuessing();
        update(); // The stroke is over: all of it once
        if (std::exchange(m_penSwallow, false))
            return;
        if (m_strip->isDragging()) {
            m_strip->release();
            return;
        }
        if (m_nav != Nav::None) {
            m_nav = Nav::None;
            updateCursor();
            if (m_viewMoved)
                invalidate();
            return;
        }
        if (m_toolPressed) {
            m_toolPressed = false;
            if (Tool *t = tool()) {
                if (!m_borrowedFrom.isEmpty())
                    e.button = Qt::LeftButton; // As the press was
                wp::agent::Journal::dispatch(t, &Tool::release, e);
            }
        }
        restoreTool();
        return;
    default:
        break;
    }
    QWidget::tabletEvent(event);
}

void CanvasView::wheelEvent(QWheelEvent *event)
{
    const QPoint pixel = event->pixelDelta();
    const QPoint angle = event->angleDelta();
    if (isScrolled() && pixel.isNull() && !(event->modifiers() & (Qt::ControlModifier | Qt::AltModifier))) {
        // Read down the strip like a page in a browser; Shift goes sideways.
        if (event->modifiers() & Qt::ShiftModifier)
            panBy({ (angle.y() + angle.x()) * 0.8, 0 });
        else
            scrollBy(-angle.y() * 1.2);
        event->accept();
        return;
    }
    if (pixel.isNull() && angle.y() && !(event->modifiers() & Qt::ControlModifier) && tool()
        && tool()->wheel(makeEvent(event->position(), Qt::NoButton, event->buttons(),
                             event->modifiers()),
            angle.y() / 120.0)) {
        update();
        event->accept();
        return;
    }
    const bool zoomGesture = (event->modifiers() & Qt::ControlModifier) || pixel.isNull();
    if (zoomGesture) {
        const double steps = angle.y() / 120.0;
        if (!qFuzzyIsNull(steps))
            setZoomAt(m_zoom * std::pow(1.2, steps), event->position());
    } else if (isScrolled()) {
        // Two fingers read down the strip, no further than its ends.
        panBy({ double(pixel.x()), 0 });
        scrollBy(-pixel.y(), false);
    } else {
        // Trackpad two-finger scroll pans.
        m_pan += QPointF(pixel);
        viewMoved();
        emit viewChanged();
    }
    event->accept();
}

ToolManager *CanvasView::toolManager() const
{
    return m_tools;
}

void CanvasView::cancelStroke()
{
    cancelGesture();
    m_strip->cancel();
}

void CanvasView::endNavigation()
{
    if (m_viewMoved)
        invalidate(); // The gesture is over: render properly now
}

void CanvasView::pickColourAt(const QPointF &viewPos)
{
    if (!m_tools || !m_tools->tool(QStringLiteral("dropper")) || !tool())
        return;
    const QString before = tool()->id();
    m_tools->setCurrentTool(QStringLiteral("dropper"));
    const ToolEvent e = makeEvent(viewPos, Qt::LeftButton, Qt::LeftButton, {});
    tool()->press(e);
    tool()->release(e);
    m_tools->setCurrentTool(before);
    update();
}

bool CanvasView::event(QEvent *event)
{
    if (event->type() == QEvent::TouchBegin || event->type() == QEvent::TouchUpdate
        || event->type() == QEvent::TouchEnd || event->type() == QEvent::TouchCancel)
        return m_touch->handle(static_cast<QTouchEvent *>(event));
    if (event->type() == QEvent::NativeGesture) {
        auto *g = static_cast<QNativeGestureEvent *>(event);
        if (g->gestureType() == Qt::ZoomNativeGesture) {
            setZoomAt(m_zoom * (1.0 + g->value()), g->position());
            return true;
        }
        if (g->gestureType() == Qt::RotateNativeGesture) {
            setRotation(m_rotation - g->value());
            return true;
        }
        if (g->gestureType() == Qt::SmartZoomNativeGesture) {
            resetView();
            return true;
        }
    }
    if (event->type() == QEvent::ShortcutOverride) {
        // Let the tool claim keys (Return, Escape, Delete...) it is using.
        auto *ke = static_cast<QKeyEvent *>(event);
        Tool *t = tool();
        if (m_holdFlipKey && !m_toolPressed
            && int(ke->key() | int(ke->modifiers() & ~Qt::KeypadModifier)) == m_holdFlipKey) {
            event->accept();
            return true;
        }
        if (m_flip.active
            && (ke->key() == Qt::Key_Escape || ke->key() == Qt::Key_Left || ke->key() == Qt::Key_Right
                || (m_flip.roll && ke->key() >= Qt::Key_1 && ke->key() <= Qt::Key_3))) {
            event->accept();
            return true;
        }
        if (isScrolled() && !(ke->modifiers() & ~Qt::KeypadModifier)
            && (ke->key() == Qt::Key_Home || ke->key() == Qt::Key_End || ke->key() == Qt::Key_PageUp
                || ke->key() == Qt::Key_PageDown || (m_strip->isDragging() && ke->key() == Qt::Key_Escape))) {
            event->accept(); // Here they read the strip, not the frames
            return true;
        }
        if ((t && t->wantsKey(ke)) || (m_toolPressed && ke->key() == Qt::Key_Escape)) {
            event->accept();
            return true;
        }
    }
    return QWidget::event(event);
}

void CanvasView::setHoldFlipKey(const QKeySequence &key)
{
    m_holdFlipKey = key.isEmpty() ? 0 : int(key[0].toCombined());
    if (!m_holdFlipKey && m_holdFlipActive) {
        m_holdFlipActive = false;
        stopFlip();
    }
}

void CanvasView::keyPressEvent(QKeyEvent *event)
{
    if (isScrolled() && !(event->modifiers() & ~Qt::KeypadModifier)) {
        if (m_strip->isDragging() && event->key() == Qt::Key_Escape) {
            m_strip->cancel();
            update();
            return;
        }
        if (m_strip->key(event->key()))
            return;
    }
    if (m_holdFlipKey && !event->isAutoRepeat()
        && int(event->key() | int(event->modifiers() & ~Qt::KeypadModifier)) == m_holdFlipKey
        && !m_flip.active && !m_toolPressed) {
        FlipSettings s;
        if (m_holdFlipSettings)
            s = m_holdFlipSettings();
        else
            s.fps = m_doc->scene().fps;
        if (startFlip(s))
            m_holdFlipActive = true;
        return;
    }
    if (m_holdFlipActive && m_holdFlipKey
        && int(event->key() | int(event->modifiers() & ~Qt::KeypadModifier)) == m_holdFlipKey)
        return; // Auto-repeat of the held key
    if (m_flip.active) {
        if (event->key() == Qt::Key_Escape) {
            stopFlip();
            return;
        }
        if (m_flip.roll && event->key() >= Qt::Key_1 && event->key() <= Qt::Key_3) {
            setRollOffset(event->key() - Qt::Key_2);
            return;
        }
        if (event->key() == Qt::Key_Left || event->key() == Qt::Key_Right) {
            flipAdvance(event->key() == Qt::Key_Right ? 1 : -1);
            return;
        }
    }
    // Says what the key does here, when it was given a meaning of its own.
    const int held = event->key() == Qt::Key_Shift ? int(modkeys::Key::Shift)
        : event->key() == Qt::Key_Control          ? int(modkeys::Key::Ctrl)
        : event->key() == Qt::Key_Alt              ? int(modkeys::Key::Alt)
                                                   : -1;
    if (Tool *t = tool(); t && held >= 0 && !event->isAutoRepeat()) {
        const QString what = modkeys::action(t->id(), modkeys::Key(held));
        if (what != QLatin1String("own") && what != QLatin1String("nothing"))
            t->showMessage(tr("%1: %2").arg(modkeys::keyName(modkeys::Key(held)),
                               modkeys::actionName(what, t->toolManager())),
                1500);
    }
    if (Tool *t = tool(); t && t->keyPress(event))
        return;
    if (event->key() == Qt::Key_Space && !event->isAutoRepeat()) {
        m_spaceDown = true;
        updateCursor();
        return;
    }
    if (event->key() == Qt::Key_Escape) {
        cancelGesture();
        return;
    }
    QWidget::keyPressEvent(event);
}

void CanvasView::keyReleaseEvent(QKeyEvent *event)
{
    if (m_holdFlipActive && !event->isAutoRepeat()
        && (int(event->key()) == (m_holdFlipKey & ~int(Qt::KeyboardModifierMask))
            || int(event->key() | int(event->modifiers() & ~Qt::KeypadModifier)) == m_holdFlipKey)) {
        m_holdFlipActive = false;
        stopFlip();
        return;
    }
    if (Tool *t = tool(); t && t->keyRelease(event))
        return;
    if (event->key() == Qt::Key_Space && !event->isAutoRepeat()) {
        m_spaceDown = false;
        updateCursor();
        return;
    }
    QWidget::keyReleaseEvent(event);
}

void CanvasView::enterEvent(QEnterEvent *event)
{
    m_hovering = true;
    m_hoverView = event->position(); // Else the outline waits in the corner
    m_hoverStage = mapToStage(m_hoverView);
    QWidget::enterEvent(event);
}

void CanvasView::leaveEvent(QEvent *event)
{
    m_hovering = false;
    update();
    QWidget::leaveEvent(event);
}

void CanvasView::focusOutEvent(QFocusEvent *event)
{
    if (toolPreview(tool()))
        cancelGesture();
    if (m_holdFlipActive) {
        m_holdFlipActive = false;
        stopFlip();
    }
    m_spaceDown = false;
    updateCursor();
    QWidget::focusOutEvent(event);
}

void CanvasView::cancelGesture()
{
    if (m_toolPressed) {
        m_toolPressed = false;
        if (Tool *t = tool())
            t->cancel();
    } else if (Tool *t = tool()) {
        t->cancel();
    }
    m_nav = Nav::None;
    stopGuessing();
    update();
    restoreTool();
}

void CanvasView::updateCursor()
{
    if (m_nav == Nav::Pan) {
        setCursor(Qt::ClosedHandCursor);
    } else if (m_spaceDown) {
        setCursor(Qt::OpenHandCursor);
    } else if (m_nav == Nav::Rotate) {
        setCursor(Qt::SizeAllCursor);
    } else if (Tool *t = tool()) {
        setCursor(t->brushCursorSize() > 0 ? brushcursor::pointer() : t->cursor());
    } else {
        setCursor(Qt::ArrowCursor);
    }
}

} // namespace wp
