#include "agent/ProjectState.h"

#include "core/DrawingDelta.h"
#include "core/Scene.h"

#include <QCryptographicHash>
#include <QDataStream>
#include <QIODevice>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QtConcurrentMap>

#include <set>
#include <vector>

namespace wp::agent {
namespace {
    constexpr QByteArrayView kMagic("WPS2");
    enum PictureKind : quint8 { Same = 0, Stored = 1, Pixels = 2 };

    QDataStream &setUp(QDataStream &s)
    {
        s.setVersion(QDataStream::Qt_6_5);
        return s;
    }

    // Common prefix and suffix: a small edit gives a small difference.
    void writeText(QDataStream &out, const QByteArray &before, const QByteArray &after)
    {
        qsizetype first = 0, last = 0;
        const qsizetype limit = qMin(before.size(), after.size());
        while (first < limit && before[first] == after[first])
            ++first;
        while (last < limit - first
            && before[before.size() - 1 - last] == after[after.size() - 1 - last])
            ++last;
        out << qint64(first) << qint64(last)
            << QByteArray::fromRawData(after.constData() + first, after.size() - first - last);
    }

    // Each drawing's own object goes back into its layer's empty list.
    void insertDrawings(QJsonObject &layer, const QHash<QString, QJsonArray> &drawings)
    {
        const auto mine = drawings.constFind(layer.value("uid").toString());
        if (mine != drawings.cend() && layer.contains("drawings"))
            layer["drawings"] = *mine;
        auto children = layer.value("children").toArray();
        if (children.isEmpty())
            return;
        for (qsizetype i = 0; i < children.size(); ++i) {
            auto child = children.at(i).toObject();
            insertDrawings(child, drawings);
            children.replace(i, child);
        }
        layer["children"] = children;
    }
}

QImage ProjectState::Picture::image() const
{
    return pixels.isNull() ? io::decodedPng(png) : pixels;
}

QByteArray ProjectState::Picture::file() const
{
    return png.isEmpty() ? io::encodedPng(pixels) : png;
}

bool ProjectState::isEncoded(const QByteArray &bytes)
{
    return bytes.startsWith(kMagic);
}

void ProjectState::writePart(QDataStream &out, Part &part, const QByteArray &text,
    const QVector<QImage> &images, Blobs *blobs)
{
    writeText(out, part.text, text);
    QVector<Picture> pictures;
    out << quint32(images.size());
    for (qsizetype i = 0; i < images.size(); ++i) {
        const QImage &now = images.at(i);
        const Picture *old = i < part.pictures.size() ? &part.pictures.at(i) : nullptr;
        if (old && old->pixels.cacheKey() == now.cacheKey()) {
            out << quint8(Same);
            pictures.append(*old);
            continue;
        }
        if (old && old->pixels.size() == now.size() && old->pixels.format() == now.format()
            && now.format() == QImage::Format_ARGB32_Premultiplied) {
            const QRect area = changedPixels(old->pixels, now);
            if (qint64(area.width()) * area.height() * 2 < qint64(now.width()) * now.height()) {
                // The recording store compresses this together with the text.
                const QImage crop = area.isEmpty() ? QImage() : now.copy(area);
                QByteArray raw;
                for (int y = 0; y < crop.height(); ++y)
                    raw.append(reinterpret_cast<const char *>(crop.constScanLine(y)),
                        qsizetype(crop.width()) * 4);
                out << quint8(Pixels) << area << raw;
                pictures.append({ {}, now });
                continue;
            }
        }
        const QByteArray png = io::encodedPng(now);
        const QByteArray id = QCryptographicHash::hash(png, QCryptographicHash::Sha256);
        if (blobs)
            blobs->insert(id, png);
        out << quint8(Stored) << id;
        pictures.append({ png, now });
    }
    part.text = text;
    part.pictures = pictures;
}

// Reads the change of one part. `part` is what it applies to (null: a new one).
bool ProjectState::readPart(QDataStream &in, const Part *part, Change &change, const Find &picture)
{
    static const Part none;
    const Part &now = part ? *part : none;
    quint32 count = 0;
    in >> change.first >> change.last >> change.middle;
    if (in.status() != QDataStream::Ok || change.first < 0 || change.last < 0
        || change.first + change.last > now.text.size())
        return false;
    in >> count;
    for (quint32 i = 0; i < count; ++i) {
        quint8 kind = 255;
        in >> kind;
        const bool known = qsizetype(i) < now.pictures.size();
        if (in.status() != QDataStream::Ok)
            return false;
        if (kind == Same && known) {
            change.pictures.append(now.pictures.at(i));
        } else if (kind == Stored) {
            QByteArray id;
            in >> id;
            const QByteArray png = picture ? picture(id) : QByteArray();
            if (png.isEmpty() || QCryptographicHash::hash(png, QCryptographicHash::Sha256) != id)
                return false;
            change.pictures.append({ png, {} });
        } else if (kind == Pixels && known) {
            QRect area;
            QByteArray raw;
            in >> area >> raw;
            QImage image = now.pictures.at(i).image();
            if (in.status() != QDataStream::Ok || image.isNull()
                || (!area.isEmpty() && !image.rect().contains(area))
                || raw.size() != (area.isEmpty() ? 0 : qint64(area.width()) * area.height() * 4))
                return false;
            if (!area.isEmpty())
                pastePixels(image,
                    QImage(reinterpret_cast<const uchar *>(raw.constData()), area.width(),
                        area.height(), qsizetype(area.width()) * 4,
                        QImage::Format_ARGB32_Premultiplied),
                    area.topLeft());
            change.pictures.append({ {}, image });
        } else {
            return false;
        }
    }
    return in.status() == QDataStream::Ok;
}

// In place where nothing else holds the text, so that a small change of a long
// drawing costs little.
void ProjectState::put(Part &part, Change &change)
{
    part.text.replace(change.first, part.text.size() - change.first - change.last, change.middle);
    part.pictures = std::move(change.pictures);
    part.read.reset();
}

QByteArray ProjectState::encode(const StateChange &change, Blobs *blobs)
{
    if (!change.scene)
        return {};
    if (change.checkpoint) {
        *this = {};
        m_nonce = io::EmbeddedImages().nonce;
    }
    QByteArray bytes(kMagic.data(), kMagic.size());
    QDataStream out(&bytes, QIODevice::WriteOnly | QIODevice::Append);
    setUp(out) << change.checkpoint << m_nonce;
    io::EmbeddedImages art;
    art.nonce = m_nonce;
    const QByteArray scene = io::sceneSkeleton(*change.scene, &art);
    m_parsed.reset();
    writePart(out, m_scene, scene, art.images, blobs);
    out << quint32(change.drawings.size());
    for (const auto &item : change.drawings) {
        out << item.key.timeline << quint64(item.key.layer) << item.key.name
            << item.drawing.has_value();
        if (!item.drawing) {
            m_drawings.erase(item.key);
            continue;
        }
        art.images.clear();
        const QByteArray text = io::drawingFragment(*item.drawing, &art);
        writePart(out, m_drawings[item.key], text, art.images, blobs);
    }
    return out.status() == QDataStream::Ok ? bytes : QByteArray();
}

bool ProjectState::apply(const QByteArray &bytes, const Find &picture)
{
    if (!isEncoded(bytes))
        return false;
    QDataStream in(bytes);
    in.skipRawData(int(kMagic.size()));
    bool checkpoint = false;
    QByteArray nonce;
    setUp(in) >> checkpoint >> nonce;
    if (in.status() != QDataStream::Ok || (!checkpoint && nonce != m_nonce))
        return false;
    // Everything is read and checked before anything changes, so that a damaged
    // step leaves the state as it was.
    ProjectState next;
    ProjectState &target = checkpoint ? next : *this;
    Change outline;
    if (!readPart(in, &target.m_scene, outline, picture))
        return false;
    quint32 count = 0;
    in >> count;
    std::vector<Change> changes;
    std::set<DrawingKey> seen;
    for (quint32 i = 0; i < count; ++i) {
        Change change;
        quint64 layer = 0;
        in >> change.key.timeline >> layer >> change.key.name >> change.present;
        change.key.layer = layer;
        if (in.status() != QDataStream::Ok || !seen.insert(change.key).second)
            return false;
        if (change.present) {
            const auto it = target.m_drawings.find(change.key);
            if (!readPart(in, it == target.m_drawings.end() ? nullptr : &it->second, change, picture))
                return false;
        }
        changes.push_back(std::move(change));
    }
    if (in.status() != QDataStream::Ok || !in.atEnd())
        return false;
    const bool moved = checkpoint || outline.first + outline.last != target.m_scene.text.size()
        || !outline.middle.isEmpty() || !outline.pictures.isEmpty();
    if (moved) {
        put(target.m_scene, outline);
        target.m_parsed.reset();
        target.m_outlineRevision = m_outlineRevision + 1;
    }
    for (Change &change : changes) {
        if (!change.present)
            target.m_drawings.erase(change.key);
        else
            put(target.m_drawings[change.key], change);
    }
    target.m_nonce = nonce;
    if (checkpoint)
        *this = std::move(next);
    return true;
}

QByteArray ProjectState::filled(const Part &part) const
{
    io::EmbeddedImages names;
    names.nonce = m_nonce;
    const QByteArray prefix = names.token(-1);
    QByteArray out;
    qsizetype at = 0;
    for (qsizetype pos = part.text.indexOf(prefix); pos >= 0;
        pos = part.text.indexOf(prefix, at)) {
        const qsizetype digits = pos + prefix.size();
        const qsizetype end = part.text.indexOf('@', digits);
        if (end < 0)
            break;
        const auto index = part.text.mid(digits, end - digits).toLongLong();
        out.append(QByteArrayView(part.text).sliced(at, pos - at));
        out.append(part.pictures.value(index).file().toBase64());
        at = end + 1;
    }
    out.append(QByteArrayView(part.text).sliced(at));
    return out;
}

QByteArray ProjectState::projectJson() const
{
    auto root = QJsonDocument::fromJson(filled(m_scene)).object();
    QHash<QString, QHash<QString, QJsonArray>> drawings; // By timeline, then layer
    for (const auto &[key, part] : m_drawings)
        drawings[key.timeline][io::idToString(key.layer)].append(
            QJsonDocument::fromJson(filled(part)).object());
    const auto fill = [&](QJsonObject scene) {
        const auto mine = drawings.value(scene.value("timelineName").toString());
        auto layers = scene.value("layers").toArray();
        for (qsizetype i = 0; i < layers.size(); ++i) {
            auto layer = layers.at(i).toObject();
            insertDrawings(layer, mine);
            layers.replace(i, layer);
        }
        scene["layers"] = layers;
        return scene;
    };
    auto scene = fill(root.value("scene").toObject());
    auto others = scene.value("otherTimelines").toArray();
    for (qsizetype i = 0; i < others.size(); ++i)
        others.replace(i, fill(others.at(i).toObject()));
    if (!others.isEmpty())
        scene["otherTimelines"] = others;
    root["scene"] = scene;
    return QJsonDocument(root).toJson(QJsonDocument::Compact);
}

std::unique_ptr<Scene> ProjectState::scene(int frame) const
{
    const auto decoded = [this](const Part &part) {
        io::EmbeddedImages art;
        art.nonce = m_nonce;
        for (const Picture &p : part.pictures)
            art.images.append(p.image());
        return art;
    };
    if (!m_parsed)
        m_parsed = io::sceneFromSkeleton(m_scene.text, decoded(m_scene));
    if (!m_parsed)
        return nullptr;
    auto scene = m_parsed->snapshot();
    // Drawings not read yet are read side by side: there are as many as layers.
    QVector<const Part *> unread;
    scene->forEachLayer([&](Layer *layer) {
        const auto it = m_drawings.find(
            { scene->timelineName, layer->uid, layer->drawingNameAt(layer->sourceFrame(frame)) });
        if (it != m_drawings.end() && !it->second.read)
            unread.append(&it->second);
    });
    QtConcurrent::blockingMap(unread, [&decoded](const Part *part) {
        part->read = std::make_shared<const Drawing>(io::drawingFromFragment(part->text, decoded(*part)));
    });
    scene->forEachLayer([&](Layer *layer) {
        const auto it = m_drawings.find(
            { scene->timelineName, layer->uid, layer->drawingNameAt(layer->sourceFrame(frame)) });
        if (it == m_drawings.end())
            return;
        layer->drawings[it->first.name] = *it->second.read;
    });
    // Instances count their own frames: symbols are read whole.
    for (const auto &[name, symbol] : scene->otherTimelines) {
        if (!symbol->symbol)
            continue;
        symbol->forEachLayer([&](Layer *layer) {
            for (const QString &cel : std::as_const(layer->exposure)) {
                const auto it = m_drawings.find({ name, layer->uid, cel });
                if (it == m_drawings.end() || layer->drawings.contains(cel))
                    continue;
                if (!it->second.read)
                    it->second.read = std::make_shared<const Drawing>(
                        io::drawingFromFragment(it->second.text, decoded(it->second)));
                layer->drawings[cel] = *it->second.read;
            }
        });
    }
    return scene;
}

} // namespace wp::agent
