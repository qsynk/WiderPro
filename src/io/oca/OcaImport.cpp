#include "OcaImport.h"

#include "core/Document.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QImageReader>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>

#include <algorithm>
#include <map>
#include <tuple>

namespace wp::io {
namespace {
    QString tr(const char *text)
    {
        return QCoreApplication::translate("wp::io::OcaImport", text);
    }
    QPointF centre(QSize size)
    {
        return { size.width() / 2., size.height() / 2. };
    }
    bool position(const QJsonObject &o, QPointF &pt)
    {
        if (!o.contains("position"))
            return true;
        auto a = o["position"].toArray();
        if (a.size() != 2 || !a[0].isDouble() || !a[1].isDouble())
            return false;
        pt = { a[0].toDouble(), a[1].toDouble() };
        return std::abs(pt.x()) <= 1000000 && std::abs(pt.y()) <= 1000000;
    }
    double opacity(const QJsonObject &o)
    {
        return o.contains("opacity") ? o["opacity"].toDouble(-1) : 1;
    }
    const QHash<QString, BlendMode> modes { { "normal", BlendMode::Normal },
        { "multiply", BlendMode::Multiply }, { "screen", BlendMode::Screen },
        { "overlay", BlendMode::Overlay }, { "darken", BlendMode::Darken },
        { "lighten", BlendMode::Lighten }, { "burn", BlendMode::ColorBurn },
        { "dodge", BlendMode::ColorDodge }, { "hard_light", BlendMode::HardLight },
        { "soft_light", BlendMode::SoftLight }, { "difference", BlendMode::Difference },
        { "exclusion", BlendMode::Exclusion }, { "add", BlendMode::Add },
        { "subtract", BlendMode::Subtract }, { "divide", BlendMode::Divide },
        { "color", BlendMode::Color }, { "hue", BlendMode::Hue },
        { "saturation", BlendMode::Saturation }, { "luminosity", BlendMode::Brightness },
        { "linear_burn", BlendMode::LinearBurn } };

    class Reader {
    public:
        Reader(const QString &path, const std::atomic_bool *cancel)
            : dir(QFileInfo(path).canonicalPath())
            , stop(cancel)
        {
        }
        OcaImport scene;
        QString parse(const QJsonObject &root);

    private:
        QDir dir;
        const std::atomic_bool *stop;
        int start = 0, layers = 0;
        bool legacyPositions = false;
        qint64 budget = 128000000; // Decoded pixels including alpha variants
        int remainingFrames = 200000;
        QHash<QString, QJsonObject> sources;
        QHash<QString, QImage> images;
        bool cancelled() const { return stop && stop->load(); }
        void warn(const QString &msg)
        {
            if (scene.warnings.size() < 100)
                scene.warnings.append(msg);
        }
        bool index(const QJsonArray &, int depth);
        QString readLayer(QJsonObject obj, QSize parent, Layer *group);
        QString readFrames(Layer &layer, const QJsonObject &obj, QSize size, int offset);
        QString image(const QString &relative, QImage &out);
    };

    bool Reader::index(const QJsonArray &list, int depth)
    {
        if (depth > 32)
            return false;
        for (auto value : list) {
            if (!value.isObject() || ++layers > 4096 || qint64(layers) * scene.duration > 10000000)
                return false;
            auto o = value.toObject();
            auto id = o["id"].toString();
            if (!id.isEmpty())
                sources.insert(id, o);
            if (!index(o["childLayers"].toArray(), depth + 1))
                return false;
        }
        return true;
    }
    QString Reader::image(const QString &relative, QImage &out)
    {
        const auto clean = QDir::cleanPath(QDir::fromNativeSeparators(relative));
        QFileInfo file(dir, clean);
        auto path = file.canonicalFilePath();
        auto local = dir.relativeFilePath(path);
        if (!QDir::isRelativePath(clean) || clean.contains(':') || !file.isFile() || path.isEmpty()
            || !QDir::isRelativePath(local) || local == ".." || local.startsWith("../"))
            return tr("Missing image or path outside the OCA folder: %1").arg(relative);
        if (images.contains(path)) {
            out = images.value(path);
            return { };
        }
        QImageReader reader(path);
        reader.setDecideFormatFromContent(true);
        auto type = reader.format();
        if (type != "png" && type != "jpeg" && type != "bmp" && type != "webp")
            return tr("Unsupported raster image: %1").arg(relative);
        auto size = reader.size();
        qint64 pixels = qint64(size.width()) * size.height();
        if (size.isEmpty() || pixels > 64000000 || pixels > budget)
            return tr("Image size or package memory limit exceeded: %1").arg(relative);
        out = reader.read().convertToFormat(QImage::Format_ARGB32_Premultiplied);
        if (out.isNull() || out.size() != size)
            return tr("Cannot decode %1. %2").arg(relative, reader.errorString());
        budget -= pixels;
        images.insert(path, out);
        return { };
    }

    QString Reader::readFrames(Layer &layer, const QJsonObject &obj, QSize size, int offset)
    {
        const auto frames = obj["frames"].toArray();
        if (!obj["frames"].isArray() || frames.size() > remainingFrames)
            return tr("Missing or excessive frame data in %1.").arg(layer.name);
        remainingFrames -= int(frames.size());
        layer.artMode[int(ArtLayer::Colour)] = ArtMode::Bitmap;
        layer.resizeExposure(scene.duration);
        using Key = std::tuple<QString, double, double, double>;
        std::map<Key, QString> names;
        QVector<bool> occupied(scene.duration);
        for (auto value : frames) {
            if (cancelled())
                return tr("Import cancelled.");
            const auto f = value.toObject();
            const auto duration = f.contains("duration") ? f["duration"].toInt(-1) : 1;
            if (!value.isObject() || duration < 1 || !f["frameNumber"].isDouble()
                || f["frameNumber"].toDouble() != f["frameNumber"].toInt())
                return tr("Invalid frame timing in %1.").arg(layer.name);
            qint64 first = qint64(f["frameNumber"].toInt()) + offset - start;
            int from = int(std::clamp<qint64>(first, 0, scene.duration));
            int to = int(std::clamp<qint64>(first + duration, 0, scene.duration));
            if (from >= to)
                continue;
            for (int n = from; n < to; ++n) {
                if (occupied[n])
                    return tr("Overlapping exposures in %1.").arg(layer.name);
                occupied[n] = true;
            }
            auto file = f["fileName"].toString();
            if (f["name"].toString() == "_blank")
                continue;
            if (file.isEmpty())
                return tr("Missing frame image in %1.").arg(layer.name);
            QPointF pos = centre(size);
            double alpha = opacity(f);
            if (!position(f, pos) || alpha < 0 || alpha > 1)
                return tr("Invalid frame position or opacity in %1.").arg(layer.name);
            // Older cropped packages repeat the layer's document position on their
            // single static cel instead of specifying a layer-local centre.
            if (legacyPositions && !obj["animated"].toBool(true) && frames.size() == 1
                && obj["position"] == f["position"])
                pos = centre(size);
            Key key { file, pos.x(), pos.y(), alpha };
            auto existing = names.find(key);
            QString name;
            if (existing != names.end())
                name = existing->second;
            else {
                Drawing drawing;
                name = f["name"].toString();
                if (name.isEmpty() || layer.drawings.count(name))
                    name = QString::number(from + 1);
                while (layer.drawings.count(name))
                    name += '_';
                drawing.name = name;
                auto &bitmap = drawing.layer(ArtLayer::Colour).bitmap;
                auto error = image(file, bitmap.image);
                if (!error.isEmpty())
                    return error;
                bitmap.origin = pos - centre(size) - centre(bitmap.image.size());
                if (alpha != 1) {
                    budget -= qint64(bitmap.image.width()) * bitmap.image.height();
                    if (budget < 0)
                        return tr("Too much image data in the OCA package.");
                    QPainter p(&bitmap.image);
                    if (!p.isActive())
                        return tr("Could not apply frame opacity.");
                    p.setCompositionMode(QPainter::CompositionMode_DestinationIn);
                    p.fillRect(bitmap.image.rect(), QColor::fromRgbF(0, 0, 0, alpha));
                }
                layer.drawings.emplace(name, std::move(drawing));
                names.emplace(key, name);
            }
            std::fill(layer.exposure.begin() + from, layer.exposure.begin() + to, name);
        }
        return { };
    }

    QString Reader::readLayer(QJsonObject obj, QSize parent, Layer *group)
    {
        if (cancelled())
            return tr("Import cancelled.");
        QString name = obj["name"].toString(tr("OCA layer"));
        auto kind = obj["type"].toString("paintlayer");
        int offset = 0;
        if (kind == "clonelayer") {
            auto source = obj["source"].toObject();
            auto original = sources.value(source["id"].toString());
            if (!original.isEmpty() && original.value("type").toString("paintlayer") == "paintlayer"
                && source["relFileName"].toString().isEmpty()
                && source["absFileName"].toString().isEmpty()) {
                for (const auto &key : { "frames", "width", "height", "animated" })
                    obj[key] = original.value(key);
                kind = "paintlayer";
                offset = source["timeOffset"].toInt();
            }
        }
        bool folder = kind == "grouplayer";
        if (!folder && kind != "paintlayer") {
            warn(tr("Skipped unsupported layer %1 (%2).").arg(name, kind));
            return { };
        }
        QSize size(obj["width"].toInt(parent.width()), obj["height"].toInt(parent.height()));
        QPointF pos = centre(parent);
        double alpha = opacity(obj);
        if (size.isEmpty() || size.width() > 1000000 || size.height() > 1000000
            || !position(obj, pos) || alpha < 0 || alpha > 1)
            return tr("Invalid dimensions, position or opacity in %1.").arg(name);
        auto layer = std::make_unique<Layer>(folder ? LayerType::Group : LayerType::Drawing, name);
        layer->visible = obj["visible"].toBool(true);
        layer->reference = obj["reference"].toBool();
        // Never clip an imported bottom layer to pre-existing artwork.
        layer->clipToBelow = obj["inheritAlpha"].toBool()
            && (group ? !group->children.empty() : !scene.layers.empty());
        auto blend = obj["blendingMode"].toString("normal");
        if (!modes.contains(blend))
            warn(tr("%1 uses Normal in place of %2.").arg(name, blend));
        layer->blend = modes.value(blend, BlendMode::Normal);
        layer->transform.channel(Channel::Opacity).setBaseValue(alpha * 100);
        auto delta = pos - centre(parent);
        layer->transform.channel(Channel::PosX).setBaseValue(delta.x());
        layer->transform.channel(Channel::PosY).setBaseValue(delta.y());
        if (folder) {
            if (obj["passThrough"].toBool())
                layer->blend = BlendMode::PassThrough;
            if (!obj["childLayers"].isArray())
                return tr("Invalid group %1.").arg(name);
            for (auto child : obj["childLayers"].toArray()) {
                auto error = readLayer(child.toObject(), size, layer.get());
                if (!error.isEmpty())
                    return error;
            }
            if (layer->children.empty())
                return { };
        } else {
            auto error = readFrames(*layer, obj, size, offset);
            if (!error.isEmpty())
                return error;
        }
        if (group)
            group->addChild(std::move(layer), 0);
        else
            scene.layers.push_back(std::move(layer));
        return { };
    }
    QString Reader::parse(const QJsonObject &root)
    {
        scene.size = { root["width"].toInt(), root["height"].toInt() };
        scene.fps = root["frameRate"].toDouble();
        legacyPositions = root["ocaVersion"].toString().startsWith("1.2.");
        start = root["startTime"].toInt();
        qint64 length = qint64(root["endTime"].toInt()) - start;
        if (!root["endTime"].isDouble() || root["endTime"].toDouble() != root["endTime"].toInt()
            || (root.contains("startTime")
                && (!root["startTime"].isDouble() || root["startTime"].toDouble() != start))
            || length < 1 || length > 100000 || scene.size.width() < 16 || scene.size.height() < 16
            || scene.size.width() > 16384 || scene.size.height() > 16384 || scene.fps < 1
            || scene.fps > 120)
            return tr("Unsupported OCA size, frame range or frame rate.");
        scene.duration = int(length);
        auto bg = root["backgroundColor"].toArray();
        scene.background = Qt::transparent;
        if (!bg.isEmpty()) {
            if (bg.size() != 4)
                return tr("Invalid background colour.");
            for (auto v : bg)
                if (v.toDouble(-1) < 0 || v.toDouble() > 1)
                    return tr("Invalid background colour.");
            scene.background = QColor::fromRgbF(
                bg[0].toDouble(), bg[1].toDouble(), bg[2].toDouble(), bg[3].toDouble());
        }
        auto list = root["layers"].toArray();
        if (!index(list, 0))
            return tr("Invalid or excessive OCA layers.");
        for (auto value : list) {
            auto error = readLayer(value.toObject(), scene.size, nullptr);
            if (!error.isEmpty())
                return error;
        }
        if (scene.layers.empty())
            return tr("No supported drawing layers in this OCA file.");
        return { };
    }
}
QString readOca(const QString &path, OcaImport &result, const std::atomic_bool *cancel)
{
    result = { };
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return file.errorString();
    constexpr int limit = 16 * 1024 * 1024;
    const auto data = file.read(limit + 1);
    if (data.size() > limit)
        return tr("The OCA manifest exceeds 16 MiB.");
    QJsonParseError syntax;
    const auto json = QJsonDocument::fromJson(data, &syntax);
    if (!json.isObject())
        return tr("Invalid OCA manifest. %1").arg(syntax.errorString());
    Reader reader(path, cancel);
    auto error = reader.parse(json.object());
    if (!error.isEmpty())
        return error;
    if (cancel && cancel->load())
        return tr("Import cancelled.");
    result = std::move(reader.scene);
    return { };
}
bool applyOca(Document &doc, OcaImport &&result, bool retainLength)
{
    if (result.layers.empty())
        return false;
    auto frames
        = retainLength ? std::max(result.duration, doc.scene().frameCount) : result.duration;
    qint64 count = doc.scene().layersInOrder().size();
    auto add = [&](auto &&self, const Layer &layer) -> void {
        ++count;
        for (auto &child : layer.children)
            self(self, *child);
    };
    for (auto &layer : result.layers)
        add(add, *layer);
    if (count * frames > 10000000)
        return false;
    doc.beginMacro(tr("Import Open Cel Animation"));
    doc.setSceneSettings(
        result.size.width(), result.size.height(), result.fps, frames, result.background);
    for (auto &layer : result.layers) {
        layer->resizeExposure(frames);
        doc.insertLayer(std::move(layer), 0, 0, tr("Import OCA layer"));
    }
    result.layers.clear();
    doc.endMacro();
    return true;
}
}
