#include "Presentation.h"

#include <QPointer>
#include <QSettings>
#include <QStackedLayout>

#include <algorithm>
#include <cstring>
#ifdef WP_QUICK
#include <QQuickItem>
#include <QQuickWidget>
#include <QSGImageNode>
#include <QSGTexture>
#include <QSGTransformNode>
#endif

namespace wp::gpu {
namespace {
    QString reason;
    QPointer<Presentation> current;
}
Options Options::load()
{
    QSettings s(QSettings::IniFormat, QSettings::UserScope, "qsynk", "WiderPro");
    s.beginGroup("performance");
    Options o;
    o.enabled
        = s.value("enabled", true).toBool() && !qEnvironmentVariableIntValue("WIDERPRO_CPU_ONLY");
    o.api = s.value("api", "Auto").toString();
    if (o.api != "Auto" && !supportedApis().contains(o.api))
        o.api = "Auto";
    if (o.api != "Auto")
        o.device = s.value("device").toString();
    o.smooth = s.value("smooth", true).toBool();
    auto budget = [&](const char *key, int def) {
        bool ok = false;
        const int n = s.value(key, def).toInt(&ok);
        return ok && n >= 32 && n <= 4096 ? n : def;
    };
    o.textureMiB = budget("textureMiB", 0);
    o.frameMiB = budget("frameMiB", 0); // 0: by the computer's memory
    return o;
}
QStringList supportedApis()
{
    QStringList apis;
#ifdef WP_QUICK
#ifdef Q_OS_WIN
    apis << "D3D11" << "D3D12";
#elif defined(Q_OS_MACOS)
    apis << "Metal";
#endif
#if QT_CONFIG(opengl)
    apis << "OpenGL";
#endif
#if QT_CONFIG(vulkan) && !defined(Q_OS_MACOS)
    apis << "Vulkan";
#endif
#endif
    return apis;
}
QString choose(const Hardware &hardware, const Options &options, bool software)
{
    if (!options.enabled)
        return { };
    for (const auto &api : supportedApis())
        if ((options.api == "Auto" || options.api == api) && hardware.available(api, software))
            return api;
    return { };
}
void Presentation::attach(QWidget *overlay)
{
    auto *stack = static_cast<QStackedLayout *>(layout());
    overlay->setAttribute(Qt::WA_OpaquePaintEvent, false);
    stack->addWidget(overlay);
    stack->setCurrentWidget(overlay);
}

QString diagnostic()
{
    const auto s = current ? current->stats() : Stats { };
    return QObject::tr(
        "Canvas: %1\n%2\nTexture uploads: %3 (%4 bytes), reuse: %5, cached payload: %6 bytes")
        .arg(s.active, current ? s.reason : reason)
        .arg(s.uploads)
        .arg(s.bytes)
        .arg(s.hits)
        .arg(s.resident);
}
#ifdef WP_QUICK
namespace {
    using Api = QSGRendererInterface;
    Api::GraphicsApi graphics(const QString &api)
    {
        if (api == "D3D11")
            return Api::Direct3D11;
        if (api == "D3D12")
            return Api::Direct3D12;
        if (api == "Vulkan")
            return Api::Vulkan;
        if (api == "Metal")
            return Api::Metal;
        return Api::OpenGL;
    }
    struct Entry {
        QSGTexture *texture;
        qint64 bytes;
    };
    // Scene graph owns the entire cache. On device loss Qt discards the node
    // tree on the rendering thread. The next synchronization rebuilds from images.
    class Root final : public QSGTransformNode {
    public:
        QHash<qint64, Entry> cache;
        QList<qint64> lru;
        qint64 bytes = 0;
        void clearNodes()
        {
            while (auto *n = firstChild()) {
                removeChildNode(n);
                delete n;
            }
        }
        ~Root() override
        {
            clearNodes();
            for (auto &e : cache)
                delete e.texture;
        }
    };
    class Planes final : public QQuickItem {
    public:
        Planes() { setFlag(ItemHasContents); }
        Stats metrics;
        QString api;
        // What was staged, by key and size only: holding the images themselves
        // would make the canvas copy a whole plane before it paints into it.
        struct Staged {
            qint64 key;
            QSize size;
        };
        QList<Staged> images;
        struct Slice {
            QImage pixels;
            QRect source;
            QRectF target;
        };
        QList<Slice> slices;

        // Only the active plane normally changes during drawing. Keep exact
        // copies of its tiles and compare rows before issuing a texture upload.
        // Include a one-pixel gutter for bilinear sampling during navigation.
        bool stage(const QList<QImage> &planes, qint64 bytes)
        {
            QList<Slice> next;
            for (int i = 0; i < planes.size(); ++i) {
                const auto &img = planes[i];
                const auto dpr = img.devicePixelRatio();
                const bool tile = planes.size() == 3 && i == 1 && img.sizeInBytes() >= (3 << 20);
                if (!tile) {
                    next.append(
                        { img, img.rect(), QRectF(QPointF(), img.deviceIndependentSize()) });
                    continue;
                }
                bytes -= img.sizeInBytes();
                constexpr int side = 512;
                for (int y = 0; y < img.height(); y += side)
                    for (int x = 0; x < img.width(); x += side) {
                        const QRect rect = QRect(x, y, side, side).intersected(img.rect());
                        const QRect padded = rect.adjusted(-1, -1, 1, 1).intersected(img.rect());
                        const auto index = next.size();
                        QImage pixels;
                        if (images.size() == 3 && images[i].size == img.size()
                            && index < slices.size()) {
                            const auto &old = slices.at(index).pixels;
                            bool equal
                                = old.size() == padded.size() && old.devicePixelRatio() == dpr;
                            if (images[i].key != img.cacheKey()) {
                                for (int row = 0; equal && row < padded.height(); ++row)
                                    equal = std::memcmp(old.constScanLine(row),
                                                img.constScanLine(padded.top() + row)
                                                    + padded.left() * 4,
                                                size_t(padded.width()) * 4)
                                        == 0;
                            }
                            if (equal)
                                pixels = old;
                        }
                        if (pixels.isNull())
                            pixels = img.copy(padded);
                        bytes += pixels.sizeInBytes();
                        if (pixels.isNull() || bytes > budget)
                            return false;
                        next.append({ pixels, rect.translated(-padded.topLeft()),
                            QRectF(QPointF(rect.topLeft()) / dpr, QSizeF(rect.size()) / dpr) });
                    }
            }
            slices = std::move(next);
            images.clear();
            for (const auto &img : planes)
                images.append({ img.cacheKey(), img.size() });
            return true;
        }
        QTransform transform;
        qint64 budget = 0;
        bool linear = false, failed = false;
        std::function<void()> fallback;
        QSGNode *updatePaintNode(QSGNode *previous, UpdatePaintNodeData *) override
        {
            auto *root = previous ? static_cast<Root *>(previous) : new Root;
            root->clearNodes();
            auto fail = [&]() {
                failed = true;
                metrics.active = "CPU";
                metrics.reason = tr("Scene graph or texture initialization failed.");
                metrics.resident = 0;
                QMetaObject::invokeMethod(this, fallback, Qt::QueuedConnection);
                delete root;
                return static_cast<QSGNode *>(nullptr);
            };
            if (window()->rendererInterface()->graphicsApi() != graphics(api))
                return fail();
            root->setMatrix(QMatrix4x4(transform));
            for (const auto &slice : std::as_const(slices)) {
                const auto &image = slice.pixels;
                const auto key = image.cacheKey();
                if (!root->cache.contains(key)) {
                    auto *t = window()->createTextureFromImage(image);
                    if (!t)
                        return fail();
                    root->cache.insert(key, { t, image.sizeInBytes() });
                    root->bytes += image.sizeInBytes();
                    ++metrics.uploads;
                    metrics.bytes += image.sizeInBytes();
                } else
                    ++metrics.hits;
                root->lru.removeOne(key);
                root->lru.append(key);
                auto *node = window()->createImageNode();
                if (!node)
                    return fail();
                node->setOwnsTexture(false);
                node->setTexture(root->cache.value(key).texture);
                node->setFiltering(linear ? QSGTexture::Linear : QSGTexture::Nearest);
                node->setSourceRect(slice.source);
                node->setRect(slice.target);
                root->appendChildNode(node);
            }
            while (root->bytes > budget && !root->lru.isEmpty()) {
                auto old = root->cache.take(root->lru.takeFirst());
                root->bytes -= old.bytes;
                delete old.texture;
            }
            metrics.active = api;
            metrics.reason.clear();
            metrics.resident = root->bytes;
            return root;
        }
    };
    // QQuickWidget uses the GUI-thread render loop, including synchronization.
    // No native handles escape Qt and no readback is needed for presentation.
    class Surface final : public Presentation {
        QQuickWidget *view;
        Planes *item;
        int limit;
        bool smooth;

    public:
        Surface(QWidget *parent, const QString &api, int maxSide, qint64 bytes, bool filter)
            : Presentation(parent)
            , view(new QQuickWidget(this))
            , item(new Planes)
            , limit(maxSide)
            , smooth(filter)
        {
            auto *layout = new QStackedLayout(this);
            layout->setStackingMode(QStackedLayout::StackAll);
            layout->setContentsMargins(0, 0, 0, 0);
            layout->addWidget(view);
            view->setAttribute(Qt::WA_TransparentForMouseEvents);
            view->setFocusPolicy(Qt::NoFocus);
            item->api = api;
            item->budget = bytes;
            item->fallback = [this] {
                update();
                if (auto *overlay = this->layout()->itemAt(1))
                    overlay->widget()->update();
            };
            connect(view, &QQuickWidget::sceneGraphError, this, [this](auto, const QString &error) {
                item->failed = true;
                item->metrics.active = "CPU";
                item->metrics.reason = error;
                item->fallback();
            });
            view->setResizeMode(QQuickWidget::SizeRootObjectToView);
            view->setContent({ }, nullptr, item);
        }
        Stats stats() const override { return item->metrics; }
        QImage readback() override { return view->grabFramebuffer(); }
        bool present(const QList<QImage> &planes, const QTransform &transform, QColor clear,
            bool moving) override
        {
            if (item->failed || planes.empty())
                return false;
            qint64 size = 0;
            for (const auto &image : planes) {
                size += image.sizeInBytes();
                if (image.format() != QImage::Format_ARGB32_Premultiplied || image.width() > limit
                    || image.height() > limit || size > item->budget) {
                    item->metrics.active = "CPU";
                    item->metrics.reason
                        = tr("Frame exceeds texture limits or uses an unsupported format.");
                    return false;
                }
            }
            const bool linear = moving && smooth;
            if (item->metrics.active == item->api && item->transform == transform
                && item->linear == linear && view->quickWindow()->color() == clear
                && planes.size() == item->images.size()
                && std::equal(planes.begin(), planes.end(), item->images.cbegin(),
                    [](const auto &a, const auto &b) { return a.cacheKey() == b.key; }))
                return true;
            if (!item->stage(planes, size)) {
                item->metrics.active = "CPU";
                item->metrics.reason = tr("Not enough texture cache space for the current tiles.");
                return false;
            }
            item->transform = transform;
            item->linear = linear;
            view->setClearColor(clear);
            item->update();
            return true;
        }
    };
}
#endif
Presentation *Presentation::create(
    QWidget *parent, const Hardware &hardware, const Options &o, bool software)
{
    const auto api = choose(hardware, o, software);
    reason = !o.enabled             ? tr("Hardware acceleration disabled.")
        : supportedApis().isEmpty() ? tr("Built without Qt Quick Widgets.")
                                    : tr("Requested hardware backend unavailable.");
#ifdef WP_QUICK
    if (api.isEmpty())
        return nullptr;
    const Adapter *selected = nullptr;
    for (const auto &a : hardware.devices) {
        if (a.api != api || (a.software && !software))
            continue;
        if (!o.device.isEmpty() && a.id != o.device)
            continue;
        if (!selected)
            selected = &a;
        else if (!o.device.isEmpty()) {
            reason = tr("Ambiguous graphics device. Choose automatic selection.");
            return nullptr;
        }
    }
    if (!selected) {
        reason = tr("Selected adapter is no longer available.");
        return nullptr;
    }
    if (selected->index >= 0) {
        const char *key = api == "Vulkan" ? "QT_VK_PHYSICAL_DEVICE_INDEX" : "QT_D3D_ADAPTER_INDEX";
        if (!qEnvironmentVariableIsSet(key))
            qputenv(key, QByteArray::number(selected->index));
    }
    QQuickWindow::setGraphicsApi(graphics(api));
    const auto automatic = selected->dedicated > 0
        ? std::clamp<qint64>(selected->dedicated / 8, 64LL << 20, 512LL << 20)
        : 192LL << 20;
    auto *surface = new Surface(parent, api, selected->maxTexture ? selected->maxTexture : 8192,
        o.textureMiB ? qint64(o.textureMiB) << 20 : automatic, o.smooth);
    current = surface;
    return surface;
#else
    Q_UNUSED(parent);
    return nullptr;
#endif
}
}
