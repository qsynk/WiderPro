#include "AnimateImport.h"

#include "XflShape.h"
#include "core/Document.h"
#include "io/export/ExportWriters.h"

#include <QUrl>

#include <cmath>
#include <map>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#else
#include <unistd.h>
#endif

namespace wp::io {
namespace {
    using namespace xfl;
    // Pixels of trimmed cels the import may keep: a quarter of the physical memory.
    qint64 celBudget()
    {
        qint64 bytes = 0;
#ifdef Q_OS_WIN
        MEMORYSTATUSEX status;
        status.dwLength = sizeof(status);
        if (GlobalMemoryStatusEx(&status))
            bytes = qint64(status.ullTotalPhys);
#else
        const qint64 pages = sysconf(_SC_PHYS_PAGES), size = sysconf(_SC_PAGESIZE);
        if (pages > 0 && size > 0)
            bytes = pages * size;
#endif
        return std::max<qint64>(bytes / 16, 64000000);
    }
    struct Reader {
        Source source;
        AnimateImport scene;
        QMap<QString, const Node *> media;
        QMap<QString, QImage> images;
        QMap<QString, QString> includes;
        std::map<QString, Node> symbols;
        QSet<QString> active;
        // Raster counts temporary pixels and only bounds the run time; stored bounds memory.
        qint64 work = 5000000, raster = Q_INT64_C(100000000000), stored = celBudget();
        int drawings = 0;
        explicit Reader(const std::atomic_bool *c)
            : source(c)
        {
        }
        void step(qint64 cost = 1)
        {
            source.check();
            if ((work -= cost) < 0)
                throw QObject::tr("Animate document is too complex.");
        }
        const Node &symbol(const QString &name)
        {
            auto it = symbols.find(name);
            if (it != symbols.end())
                return it->second;
            const QString path = includes.value(name);
            if (path.isEmpty())
                throw QObject::tr("Missing library symbol %1.").arg(name);
            auto xml = source.xml(source.read(path, 8 << 20));
            if (xml.tag != "DOMSymbolItem")
                throw QObject::tr("Invalid Animate symbol.");
            return symbols.emplace(name, std::move(xml)).first->second;
        }
        int length(const Node &layers)
        {
            int duration = 0;
            for (const auto &l : layers.children) {
                int last = 0;
                for (const auto &f : l.child("frames").children) {
                    step();
                    int i = f.integer("index"), n = f.integer("duration", 1);
                    if (f.tag != "DOMFrame" || i < last || !n || i + n > 100000)
                        throw QObject::tr("Overlapping or invalid Animate frames.");
                    last = i + n;
                    if (!f.attr("tweenType").isEmpty() && f.attr("tweenType") != "none")
                        source.warn(QObject::tr("Tweens use their authored key poses."));
                }
                duration = std::max(last, duration);
            }
            return duration;
        }
        bool visible(const Node &l, const Node &layers)
        {
            const Node *n = &l;
            for (int depth = 0; depth < 64; ++depth) {
                if (n->attr("visible") == "false")
                    return false;
                if (!n->attrs.contains("parentLayerIndex"))
                    return true;
                auto i = n->integer("parentLayerIndex");
                if (i >= int(layers.children.size()))
                    break;
                n = &layers.children[i];
            }
            throw QObject::tr("Invalid layer hierarchy.");
        }
        void drawBitmap(QPainter &p, const QImage &image)
        {
            const double opacity = p.opacity();
            if (opacity <= 0.)
                return;
            if (opacity >= 1.) {
                p.drawImage(QPointF(), image);
                return;
            }
            // Apply instance and ancestor opacity once before Qt transforms the
            // bitmap. Raster backends round constant painter opacity differently.
            if ((raster -= qint64(image.width()) * image.height()) < 0)
                throw QObject::tr("Animate raster budget exceeded.");
            auto pixels = image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
            auto *bits = pixels.bits(); // Detach from the cached asset before editing.
            if (!bits)
                throw QObject::tr("Insufficient memory for Animate bitmap.");
            const int factor = qRound(opacity * 65535.);
            auto scale = [factor](int v) { return (v * factor + 32767) / 65535; };
            for (int y = 0; y < pixels.height(); ++y) {
                source.check();
                auto *row = reinterpret_cast<QRgb *>(bits + y * pixels.bytesPerLine());
                for (int x = 0; x < pixels.width(); ++x) {
                    const auto c = row[x];
                    row[x] = qRgba(scale(qRed(c)), scale(qGreen(c)), scale(qBlue(c)),
                        scale(qAlpha(c)));
                }
            }
            p.setOpacity(1.);
            p.drawImage(QPointF(), pixels);
            p.setOpacity(opacity);
        }
        bool draw(QPainter &p, const Node &items, int age, int depth)
        {
            if (depth > 32)
                throw QObject::tr("Animate symbol nesting exceeds 32 levels.");
            bool animated = false;
            for (const auto &n : items.children) {
                step();
                if (n.attr("visible") == "false")
                    continue;
                auto &m = n.child("matrix").child("Matrix");
                QTransform t(m.number("a", 1), m.number("b"), m.number("c"), m.number("d", 1),
                    m.number("tx"), m.number("ty"));
                p.save();
                p.setWorldTransform(t, true);
                const auto world = p.worldTransform();
                for (auto v :
                    { world.m11(), world.m12(), world.m21(), world.m22(), world.dx(), world.dy() })
                    if (!std::isfinite(v) || std::abs(v) > 1000000)
                        throw QObject::tr("Excessive Animate transform.");
                const auto &colour = n.child("color").child("Color");
                p.setOpacity(p.opacity() * std::clamp(colour.number("alphaMultiplier", 1), 0., 1.));
                if (!n.child("filters").tag.isEmpty()
                    || colour.attrs.size() > colour.attrs.count("alphaMultiplier"))
                    source.warn(QObject::tr(
                        "Filters and colour adjustments other than alpha were ignored."));
                const auto name = n.attr("libraryItemName");
                if (n.tag == "DOMBitmapInstance") {
                    if (!media.contains(name))
                        throw QObject::tr("Unknown bitmap %1.").arg(name);
                    if (!images.contains(name))
                        images.insert(name, source.image(*media.value(name)));
                    drawBitmap(p, images.value(name));
                } else if (n.tag == "DOMGroup") {
                    animated |= draw(p, n.child("members"), age, depth + 1);
                } else if (n.tag == "DOMShape") {
                    step(n.child("edges").children.size());
                    if (!drawShape(p, n))
                        source.warn(QObject::tr("Some vector edges or fills could not be drawn."));
                } else if (n.tag == "DOMSymbolInstance") {
                    if (active.contains(name))
                        throw QObject::tr("Recursive Animate symbol.");
                    active.insert(name);
                    const auto &layers
                        = symbol(name).child("timeline").child("DOMTimeline").child("layers");
                    const int count = length(layers);
                    if (!count)
                        throw QObject::tr("Empty symbol timeline.");
                    int frame = n.integer("firstFrame");
                    const QString mode = n.attr("loop");
                    if (mode != "single frame") {
                        animated |= count > 1;
                        frame += age;
                    }
                    frame = mode == "play once" ? std::min(frame, count - 1) : frame % count;
                    for (auto it = layers.children.rbegin(); it != layers.children.rend(); ++it) {
                        if (!visible(*it, layers) || it->attr("layerType") == "guide")
                            continue;
                        for (const auto &f : it->child("frames").children) {
                            const int start = f.integer("index");
                            if (frame >= start && frame < start + f.integer("duration", 1)) {
                                draw(p, f.child("elements"), frame - start, depth + 1);
                                break;
                            }
                        }
                    }
                    active.remove(name);
                } else
                    source.warn(QObject::tr("Skipped unsupported element %1.").arg(n.tag.left(64)));
                p.restore();
            }
            return animated;
        }
        void render(Layer &layer, const Node &frame, int offset)
        {
            const auto &elements = frame.child("elements");
            if (elements.children.empty())
                return;
            int start = offset + frame.integer("index"), duration = frame.integer("duration", 1);
            for (int age = 0; age < duration; ++age) {
                step();
                if ((raster -= qint64(scene.size.width()) * scene.size.height()) < 0)
                    throw QObject::tr("Animate raster budget exceeded.");
                QImage img(scene.size, QImage::Format_ARGB32_Premultiplied);
                if (img.isNull())
                    throw QObject::tr("Insufficient memory for Animate frame.");
                img.fill(Qt::transparent);
                QPainter p(&img);
                p.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
                bool animated = draw(p, elements, age, 0);
                p.end();
                auto cell = makeSpriteFrame(img, { }, true);
                if (cell.image.isNull()
                    || (stored -= qint64(cell.image.width()) * cell.image.height()) < 0)
                    throw QObject::tr("Animate cel memory limit exceeded.");
                if (cell.image.size() != QSize(1, 1) || qAlpha(cell.image.pixel(0, 0))) {
                    Drawing drawing;
                    QString key = QString::number(start + age + 1);
                    drawing.name = key;
                    auto &bitmap = drawing.layer(ArtLayer::Colour).bitmap;
                    bitmap.setImage(cell.image);
                    bitmap.origin = QPointF(cell.offset)
                        - QPointF(scene.size.width() / 2., scene.size.height() / 2.);
                    layer.drawings.emplace(key, std::move(drawing));
                    std::fill(layer.exposure.begin() + start + age,
                        layer.exposure.begin() + start + (animated ? age + 1 : duration), key);
                    ++drawings;
                }
                if (!animated)
                    break;
            }
        }
        void parse(const Node &document)
        {
            if (document.tag != "DOMDocument")
                throw QObject::tr("Expected an Animate DOMDocument.");
            scene.size = { document.integer("width", 550), document.integer("height", 400) };
            scene.fps = document.number("frameRate", 24);
            scene.background = QColor(document.attr("backgroundColor").isEmpty()
                    ? "#ffffff"
                    : document.attr("backgroundColor"));
            if (!scene.background.isValid() || scene.size.width() < 16 || scene.size.height() < 16
                || scene.size.width() > 16384 || scene.size.height() > 16384
                || qint64(scene.size.width()) * scene.size.height() > 64000000 || scene.fps < 1
                || scene.fps > 120)
                throw QObject::tr("Unsupported Animate stage or frame rate.");
            for (auto &item : document.child("media").children) {
                if (item.tag == "DOMBitmapItem")
                    media.insert(item.attr("name"), &item);
                else
                    source.warn(QObject::tr("Audio and video media were skipped."));
            }
            for (auto &entry : document.child("symbols").children) {
                auto path = QUrl::fromPercentEncoding(entry.attr("href").toUtf8());
                if (path.startsWith("LIBRARY/"))
                    path.remove(0, 8);
                if (path.endsWith(".xml", Qt::CaseInsensitive))
                    includes.insert(path.chopped(4), "LIBRARY/" + path);
            }
            const auto &timelines = document.child("timelines").children;
            std::vector<int> lengths;
            qint64 columns = 0;
            for (auto &tl : timelines) {
                const auto &layers = tl.child("layers");
                int len = length(layers);
                lengths.push_back(len);
                columns += layers.children.size();
                if ((scene.duration += len) > 100000 || columns > 4096
                    || columns * scene.duration > 10000000)
                    throw QObject::tr("Animate timeline is too large.");
            }
            int offset = 0, index = 0;
            for (auto &tl : timelines) {
                const auto &layers = tl.child("layers");
                for (auto &n : layers.children) {
                    step();
                    const auto type = n.attr("layerType");
                    if (type == "folder" || type == "guide" || type == "mask") {
                        source.warn(QObject::tr(
                            "Folders are flattened. Guide and mask artwork is skipped."));
                        continue;
                    }
                    auto name = n.attr("name");
                    if (timelines.size() > 1)
                        name = tl.attr("name") + " / " + name;
                    auto l = std::make_unique<Layer>(LayerType::Drawing, name);
                    l->visible = visible(n, layers);
                    l->locked = n.attr("locked") == "true";
                    l->artMode[int(ArtLayer::Colour)] = ArtMode::Bitmap;
                    l->exposure.resize(scene.duration);
                    for (const auto &f : n.child("frames").children)
                        render(*l, f, offset);
                    scene.layers.push_back(std::move(l));
                }
                offset += lengths[index++];
            }
            if (!drawings)
                throw QObject::tr("No supported artwork on the Animate stage.");
            scene.warnings = source.warnings;
        }
    };
}
QString readAnimate(const QString &path, AnimateImport &result, const std::atomic_bool *cancel)
{
    result = { };
    try {
        Reader reader(cancel);
        reader.parse(reader.source.open(path));
        reader.source.check();
        result = std::move(reader.scene);
        return { };
    } catch (const QString &error) {
        return error;
    }
}
bool applyAnimate(Document &doc, AnimateImport &&result, bool retainLength)
{
    const auto frames
        = retainLength ? std::max(result.duration, doc.scene().frameCount) : result.duration;
    if (result.layers.empty()
        || (doc.scene().layersInOrder().size() + qint64(result.layers.size())) * frames > 10000000)
        return false;
    doc.beginMacro(QObject::tr("Import Adobe Animate"));
    doc.setSceneSettings(
        result.size.width(), result.size.height(), result.fps, frames, result.background);
    for (auto it = result.layers.rbegin(); it != result.layers.rend(); ++it) {
        (*it)->resizeExposure(frames);
        doc.insertLayer(std::move(*it), 0, 0, QObject::tr("Import Animate layer"));
    }
    result.layers.clear();
    doc.endMacro();
    return true;
}
}
