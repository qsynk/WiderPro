#include "io/ProjectContainer.h"

#include "io/ProjectHooks.h"
#include "widerpro_rs.h"

#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMultiHash>
#include <QMutex>
#include <QSet>
#include <QThreadPool>
#include <QtConcurrent/QtConcurrentMap>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <map>

namespace wp::io {

namespace {

    // SpaceChunk: one part of a 3D scene (its settings, a mesh or a picture).
    // SoundChunk: a piece of a sound file as it was imported.
    // HistoryChunk: an earlier state of a drawing (core/DrawingHistory.h). Only
    // the "history" list of the project names them, so older versions read the
    // file and leave them out.
    enum ChunkKind { MetaChunk = 1, DrawingChunk = 2, PictureChunk = 3, SpaceChunk = 4, SoundChunk = 5,
        HistoryChunk = 6 };
    constexpr qsizetype soundBlock = 16 * 1024 * 1024;
    enum PartKind { BytesPart = 0, NumbersPart = 1, PixelsPart = 2 };

    QString tr(const char *s)
    {
        return QCoreApplication::translate("wp::io", s);
    }

    using PackedPtr = std::shared_ptr<WpPacked>;
    using ChunkPtr = std::unique_ptr<WpChunk, decltype(&wp_chunk_free)>;

    // Where a chunk was written: up to two files, the newest first (the project
    // and its autosave).
    struct Place {
        QString file;
        WpEntry entry {};
    };
    using Places = QVector<Place>;

    // A drawing as it was written. Holding it keeps its vector data in place,
    // so any edit makes new data and cannot go unnoticed. Bitmaps are not held:
    // an image's key changes with every change and is never used again.
    struct SavedDrawing {
        Drawing held;
        QVector<qint64> images;
        Places places;
    };

    // Every member is named, so that a new one cannot be forgotten here: these
    // stop compiling when Drawing or what is in it gains a member.
    QVector<qint64> imageKeys(const Drawing &d)
    {
        QVector<qint64> keys;
        for (const ArtContent &a : d.art)
            keys << a.bitmap.image.cacheKey();
        for (const auto &[id, a] : d.subArt)
            keys << a.bitmap.image.cacheKey();
        return keys;
    }

    bool sameCanvas(const BitmapCanvas &a, const BitmapCanvas &b)
    {
        const auto &[image, origin, scale] = b;
        Q_UNUSED(image) // Compared by key
        return a.origin.x() == origin.x() && a.origin.y() == origin.y() && a.scale == scale;
    }

    bool sameContent(const ArtContent &a, const ArtContent &b)
    {
        const auto &[fills, strokes, bitmap] = b;
        return a.fills.constData() == fills.constData() && a.fills.size() == fills.size()
            && a.strokes.constData() == strokes.constData() && a.strokes.size() == strokes.size()
            && sameCanvas(a.bitmap, bitmap);
    }

    // The name is not part of a drawing's chunk: a renamed or duplicated
    // drawing is the same artwork.
    bool sameDrawing(const SavedDrawing &a, const Drawing &b, const QVector<qint64> &keys)
    {
        const auto &[name, mark, retake, retakeRound, art, subArt, pivot, references] = b;
        Q_UNUSED(name)
        const Drawing &h = a.held;
        if (h.mark != mark || h.retake != retake || h.retakeRound != retakeRound
            || h.pivot.x() != pivot.x() || h.pivot.y() != pivot.y()
            || h.references.constData() != references.constData()
            || h.references.size() != references.size() || h.subArt.size() != subArt.size()
            || a.images != keys)
            return false;
        for (int i = 0; i < kArtLayerCount; ++i)
            if (!sameContent(h.art[size_t(i)], art[size_t(i)]))
                return false;
        auto it = h.subArt.begin();
        for (const auto &[id, content] : subArt) {
            if (it->first != id || !sameContent(it->second, content))
                return false;
            ++it;
        }
        return true;
    }

    size_t signature(const Drawing &d, const QVector<qint64> &keys)
    {
        size_t h = qHashRange(keys.cbegin(), keys.cend(), size_t(d.mark));
        h = qHashMulti(h, d.references.constData(), d.retakeRound, d.subArt.size());
        for (const ArtContent &a : d.art)
            h = qHashMulti(h, a.fills.constData(), a.strokes.constData());
        for (const auto &[id, a] : d.subArt)
            h = qHashMulti(h, id, a.fills.constData(), a.strokes.constData());
        return h;
    }

    SavedDrawing remember(const Drawing &d)
    {
        SavedDrawing s { d, imageKeys(d), {} };
        s.held.name.clear();
        for (ArtContent &a : s.held.art)
            a.bitmap.image = QImage();
        for (auto &[id, a] : s.held.subArt)
            a.bitmap.image = QImage();
        return s;
    }

    void addPlace(Places &places, const Place &newest)
    {
        places.removeIf([&](const Place &p) { return p.file == newest.file; });
        places.prepend(newest);
        while (places.size() > 2)
            places.removeLast();
    }

} // namespace

struct SaveCache::Data {
    QMutex mutex;
    QMultiHash<size_t, SavedDrawing> drawings;
    QHash<QString, Places> sounds;
    QHash<qint64, Places> pictures; // By QImage::cacheKey()
    QHash<quint64, Places> parts; // Of 3D scenes, by their names

    Places find(const Drawing &d)
    {
        const auto keys = imageKeys(d);
        const size_t h = signature(d, keys);
        const QMutexLocker lock(&mutex);
        for (auto it = drawings.constFind(h); it != drawings.constEnd() && it.key() == h; ++it)
            if (sameDrawing(*it, d, keys))
                return it->places;
        return {};
    }
};

SaveCache::SaveCache()
    : m_data(std::make_unique<Data>())
{
}

SaveCache::~SaveCache() = default;

void SaveCache::clear()
{
    const QMutexLocker lock(&m_data->mutex);
    m_data->drawings.clear();
    m_data->pictures.clear();
    m_data->parts.clear();
    m_data->sounds.clear();
}

namespace {

    QString message(const WpError &e)
    {
        const QString detail = QString::fromUtf8(e.text);
        switch (e.code) {
        case 1:
            return tr("The disk is full. The file was left unchanged.");
        case 2:
            return tr("You are not allowed to write there: %1").arg(detail);
        case 3:
            return tr("This project was saved by a newer version of WiderPro.");
        case 4:
            return tr("The file is damaged: %1").arg(detail);
        case 5:
            return tr("A file with that name is already there.");
        default:
            return tr("Could not write the file: %1").arg(detail);
        }
    }

    WpPart bytesPart(const QByteArray &b)
    {
        return { BytesPart, 0, 0, b.constData(), uint64_t(b.size()) };
    }

    WpPart numbersPart(const std::vector<double> &v, uint32_t stride)
    {
        return { NumbersPart, 0, stride, v.data(), uint64_t(v.size()) };
    }

    bool storable(const QImage &img)
    {
        // The reader has the same limits. Never publish an unreadable bitmap.
        return !img.isNull() && img.width() <= 32767 && img.height() <= 32767
            && qint64(img.width()) * img.height() <= 64LL * 1024 * 1024;
    }

    // Pictures must outlive the parts that point into them.
    bool addPictures(const QVector<QImage> &pictures, QVector<QImage> &keep, QVector<WpPart> &parts)
    {
        for (const QImage &picture : pictures) {
            if (!storable(picture))
                return false;
            keep << picture.convertToFormat(QImage::Format_ARGB32_Premultiplied);
            const QImage &img = keep.last();
            if (img.isNull())
                return false;
            parts.append({ PixelsPart, uint32_t(img.width()), uint32_t(img.height()),
                img.constBits(), uint64_t(img.bytesPerLine()) });
        }
        return true;
    }

    PackedPtr pack(const QVector<WpPart> &parts, WpError *error)
    {
        return PackedPtr(
            wp_packed_new(parts.constData(), int32_t(parts.size()), error), wp_packed_free);
    }

    struct Packing {
        PackedPtr packed;
        WpError error {};
        bool pictureTooLarge = false;
    };

    // The fixed nonce: tokens only ever stand where a picture was.
    EmbeddedImages chunkImages()
    {
        EmbeddedImages images;
        images.nonce = "chunk";
        return images;
    }

    Packing packDrawing(const Drawing &d)
    {
        std::vector<double> points, elements;
        EmbeddedImages art = chunkImages();
        QByteArray json;
        {
            detail::Hooks hooks;
            hooks.pointsOut = &points;
            hooks.elementsOut = &elements;
            hooks.imagesOut = &art;
            const detail::ScopedHooks scope(hooks);
            QJsonObject o = drawingToJson(d);
            o.remove("name");
            json = QJsonDocument(o).toJson(QJsonDocument::Compact);
        }
        Packing result;
        QVector<WpPart> parts { bytesPart(json), numbersPart(points, 5), numbersPart(elements, 3) };
        QVector<QImage> keep;
        keep.reserve(art.images.size());
        if (!addPictures(art.images, keep, parts))
            result.pictureTooLarge = true;
        else
            result.packed = pack(parts, &result.error);
        return result;
    }

    // One picture of the rest of the project (a mask, the colour model).
    Packing packPicture(const QImage &image)
    {
        Packing result;
        QVector<WpPart> parts;
        QVector<QImage> keep;
        keep.reserve(1);
        if (!addPictures({ image }, keep, parts))
            result.pictureTooLarge = true;
        else
            result.packed = pack(parts, &result.error);
        return result;
    }

    // One piece of a 3D scene, ready to be written.
    Packing packBytes(const QByteArray &bytes)
    {
        Packing result;
        result.packed = pack({ bytesPart(bytes) }, &result.error);
        return result;
    }

    struct SpacePiece {
        const Scene3D *space;
        int part; // -1: the settings
        quint64 name; // Of a part
    };

    QString tooLarge()
    {
        return tr("An embedded image is too large or could not be encoded. The file "
                  "was left unchanged.");
    }

} // namespace

QByteArray packDrawingState(const Drawing &drawing)
{
    const Packing p = packDrawing(drawing);
    if (!p.packed)
        return {};
    uint64_t length = 0, raw = 0;
    const uint8_t *data = wp_packed_bytes(p.packed.get(), &length, &raw);
    // The unpacked length in front: unpacking needs it.
    QByteArray out(reinterpret_cast<const char *>(&raw), sizeof raw);
    out.append(reinterpret_cast<const char *>(data), qsizetype(length));
    return out;
}

bool saveProject(const Scene &scene, const QString &path, const SaveOptions &options,
    QString *error, const Progress &progress)
{
    const auto fail = [&](const QString &text) {
        if (error)
            *error = text;
        return false;
    };
    std::atomic<bool> cancelled { false };
    double done = 0;
    const auto goOn = [&] {
        if (!cancelled && progress && !progress(done))
            cancelled = true;
        return !cancelled.load();
    };
    if (!goOn())
        return fail(tr("Cancelled."));

    // The project without its drawings. Each drawing becomes one chunk, and
    // drawings that share all their artwork share it.
    QVector<const Drawing *> drawings;
    QMultiHash<size_t, int> shared;
    std::vector<double> points, elements;
    EmbeddedImages art = chunkImages();
    // 3D scenes: a chunk for the settings of each, and one for each mesh and
    // picture, which is taken over from the last file when it did not change.
    QVector<SpacePiece> pieces;
    QHash<quint64, int> pieceOf;
    QJsonObject project;
    detail::Sources sounds;
    {
        detail::Hooks hooks;
        hooks.pointsOut = &points;
        hooks.elementsOut = &elements;
        hooks.imagesOut = &art;
        hooks.soundOut = &sounds;
        hooks.drawingOut = [&](const Drawing &d) -> QJsonValue {
            const auto keys = imageKeys(d);
            const size_t h = signature(d, keys);
            int chunk = -1;
            for (auto it = shared.constFind(h); it != shared.constEnd() && it.key() == h; ++it)
                if (sameDrawing(remember(*drawings[it.value()]), d, keys)) {
                    chunk = it.value();
                    break;
                }
            if (chunk < 0) {
                chunk = int(drawings.size());
                drawings.append(&d);
                shared.insert(h, chunk);
            }
            return QJsonObject { { "chunk", chunk }, { "name", d.name } };
        };
        hooks.spaceOut = [&](const Scene3D &space) {
            const int state = int(pieces.size());
            pieces.append({ &space, -1, 0 });
            QJsonArray parts;
            const QVector<quint64> names = space.partNames();
            for (int i = 0; i < names.size(); ++i) {
                int at = pieceOf.value(names[i], -1);
                if (at < 0) {
                    at = int(pieces.size());
                    pieces.append({ &space, i, names[i] });
                    pieceOf.insert(names[i], at);
                }
                parts.append(at);
            }
            return QJsonObject { { "state", state }, { "parts", parts } };
        };
        const detail::ScopedHooks scope(hooks);
        project = sceneToJson(scene);
    }
    auto data = project.value("scene").toObject();
    detail::mapSources(data, QFileInfo(path).absoluteDir(), true);
    project["scene"] = data;

    SaveCache none;
    SaveCache::Data &cache = options.cache ? options.cache->data() : none.data();
    const QString target = QFileInfo(path).absoluteFilePath();
    WpError why {};
    std::unique_ptr<WpWriter, decltype(&wp_writer_free)> writer(
        wp_writer_new(target.toUtf8().constData(), &why), wp_writer_free);
    if (!writer)
        return fail(message(why));

    // -1 when no earlier file holds the chunk any more.
    const auto copy = [&](const Places &places, bool *broken) -> qint64 {
        for (const Place &p : places) {
            const qint64 at = wp_writer_copy(
                writer.get(), p.file.toUtf8().constData(), &p.entry, &why);
            if (at >= 0)
                return at;
            if (at == -2) {
                *broken = true;
                return -1;
            }
        }
        return -1;
    };
    SaveStats stats;
    const double total = double(drawings.size() + art.images.size() + 1);
    // Writes chunk `number`, from an earlier file or freshly packed.
    const auto put = [&](int kind, const Places &places, const Packing &ready,
                         const std::function<Packing()> &make) -> bool {
        bool broken = false;
        if (!places.isEmpty() && copy(places, &broken) >= 0) {
            ++stats.copied;
            return true;
        }
        if (broken)
            return fail(message(why));
        const Packing fresh = ready.packed || ready.pictureTooLarge ? ready : make();
        if (fresh.pictureTooLarge)
            return fail(tooLarge());
        if (!fresh.packed)
            return fail(message(fresh.error));
        if (wp_writer_add(writer.get(), kind, fresh.packed.get(), &why) < 0)
            return fail(message(why));
        ++stats.encoded;
        return true;
    };

    // Drawings in groups: packed on several threads, written in order, so that
    // only one group of them is in memory.
    const int window = 8 * detail::codecPool()->maxThreadCount();
    struct Job {
        const Drawing *drawing;
        Places places;
    };
    for (int first = 0; first < drawings.size(); first += window) {
        QList<Job> jobs;
        for (int i = first; i < std::min(first + window, int(drawings.size())); ++i)
            jobs.append({ drawings[i], cache.find(*drawings[i]) });
        const auto packed = QtConcurrent::blockingMapped<QList<Packing>>(
            detail::codecPool(), jobs, [&](const Job &job) {
                return job.places.isEmpty() && !cancelled ? packDrawing(*job.drawing) : Packing();
            });
        for (int i = 0; i < jobs.size(); ++i) {
            done = (first + i) / total;
            if (!goOn())
                return fail(tr("Cancelled."));
            if (!put(DrawingChunk, jobs[i].places, packed[i],
                    [&] { return packDrawing(*jobs[i].drawing); }))
                return false;
        }
    }
    const int firstPicture = int(drawings.size());
    QByteArray pictureList;
    for (int i = 0; i < art.images.size(); ++i) {
        done = (firstPicture + i) / total;
        if (!goOn())
            return fail(tr("Cancelled."));
        const QImage &img = art.images[i];
        Places places;
        {
            const QMutexLocker lock(&cache.mutex);
            places = cache.pictures.value(img.cacheKey());
        }
        if (!put(PictureChunk, places, {}, [&] { return packPicture(img); }))
            return false;
        const quint32 chunk = quint32(firstPicture + i);
        pictureList.append(reinterpret_cast<const char *>(&chunk), sizeof chunk);
    }
    const int firstPiece = firstPicture + int(art.images.size());
    QByteArray pieceList;
    for (int i = 0; i < pieces.size(); ++i) {
        if (!goOn())
            return fail(tr("Cancelled."));
        const SpacePiece &piece = pieces[i];
        Places places;
        if (piece.part >= 0) {
            const QMutexLocker lock(&cache.mutex);
            places = cache.parts.value(piece.name);
        }
        if (!put(SpaceChunk, places, {}, [&] {
                return packBytes(
                    piece.part < 0 ? piece.space->state() : piece.space->part(piece.part));
            }))
            return false;
        const quint32 chunk = quint32(firstPiece + i);
        pieceList.append(reinterpret_cast<const char *>(&chunk), sizeof chunk);
    }
    // A recording may be larger than the container's per-chunk limit.
    const int firstSound = firstPiece + int(pieces.size());
    QStringList soundKeys;
    QJsonObject files;
    for (auto it = sounds.cbegin(); it != sounds.cend(); ++it) {
        const auto &bytes = (*it)->bytes;
        QJsonArray chunks;
        for (qsizetype at = 0; at < bytes.size(); at += soundBlock) {
            if (!goOn())
                return fail(tr("Cancelled."));
            const QString key = it.key() + QString::number(chunks.size());
            Places places;
            {
                const QMutexLocker lock(&cache.mutex);
                places = cache.sounds.value(key);
            }
            if (!put(SoundChunk, places, {}, [&] {
                    Packing p;
                    const auto part = QByteArray::fromRawData(
                        bytes.constData() + at, std::min(soundBlock, bytes.size() - at));
                    p.packed = pack({ bytesPart(part) }, &p.error);
                    return p;
                }))
                return false;
            chunks.append(firstSound + int(soundKeys.size()));
            soundKeys.append(key);
        }
        files[it.key()] = chunks;
    }
    if (!files.isEmpty())
        project["soundFiles"] = files;
    // Earlier states of drawings, of layers that are still there.
    const int firstState = firstSound + int(soundKeys.size());
    int states = 0;
    QJsonArray historyList;
    const auto writeHistory = [&](const Scene &timeline) {
        for (const DrawingStatePtr &state : timeline.history.states) {
            const QByteArray bytes = state->packed();
            if (bytes.isEmpty() || !timeline.findLayer(state->layer))
                continue;
            if (!put(HistoryChunk, {}, {}, [&] { return packBytes(bytes); }))
                return false;
            historyList.append(QJsonObject { { "timeline", timeline.timelineName },
                { "layer", idToString(state->layer) }, { "name", state->name },
                { "when", double(state->when) }, { "chunk", firstState + states++ } });
        }
        return true;
    };
    if (!writeHistory(scene))
        return false;
    for (const auto &[name, other] : scene.otherTimelines)
        if (!writeHistory(*other))
            return false;
    if (!historyList.isEmpty())
        project["history"] = historyList;
    {
        const QByteArray json = QJsonDocument(project).toJson(QJsonDocument::Compact);
        Packing meta;
        meta.packed = pack({ bytesPart(json), numbersPart(points, 5), numbersPart(elements, 3),
                               bytesPart(pictureList), bytesPart(pieceList) },
            &meta.error);
        if (json.isEmpty() || !put(MetaChunk, {}, meta, [&] { return meta; }))
            return json.isEmpty() ? fail(tr("Could not write the complete file. Check "
                                            "available disk space."))
                                  : false;
    }

    // Where everything lies now, before the writer is gone.
    QVector<WpEntry> entries(firstState + states);
    for (int i = 0; i < entries.size(); ++i)
        wp_writer_entry(writer.get(), uint32_t(i), &entries[i]);
    done = 1;
    if (!goOn())
        return fail(tr("Cancelled."));
    if (!wp_writer_finish(writer.release(), options.keepExisting, &why))
        return fail(message(why));

    if (options.cache) {
        QMultiHash<size_t, SavedDrawing> now;
        QHash<qint64, Places> pictures;
        for (int i = 0; i < drawings.size(); ++i) {
            SavedDrawing s = remember(*drawings[i]);
            s.places = cache.find(*drawings[i]);
            addPlace(s.places, { target, entries[i] });
            now.insert(signature(*drawings[i], s.images), std::move(s));
        }
        for (int i = 0; i < art.images.size(); ++i) {
            const qint64 key = art.images[i].cacheKey();
            const QMutexLocker lock(&cache.mutex);
            Places places = cache.pictures.value(key);
            addPlace(places, { target, entries[firstPicture + i] });
            pictures.insert(key, places);
        }
        QHash<quint64, Places> parts;
        for (int i = 0; i < pieces.size(); ++i) {
            if (pieces[i].part < 0)
                continue;
            const QMutexLocker lock(&cache.mutex);
            Places places = cache.parts.value(pieces[i].name);
            addPlace(places, { target, entries[firstPiece + i] });
            parts.insert(pieces[i].name, places);
        }
        const QMutexLocker lock(&cache.mutex);
        // Keep what other files still hold; this file holds only the new chunks.
        const auto elsewhere = [&](Places &places) {
            places.removeIf([&](const Place &p) { return p.file == target; });
            return !places.isEmpty();
        };
        for (auto it = cache.drawings.begin(); it != cache.drawings.end(); ++it) {
            const size_t h = it.key();
            bool replaced = false;
            for (auto n = now.constFind(h); n != now.constEnd() && n.key() == h; ++n)
                replaced = replaced || sameDrawing(*n, it->held, it->images);
            if (!replaced && elsewhere(it->places))
                now.insert(h, *it);
        }
        cache.drawings = std::move(now);
        cache.pictures = std::move(pictures);
        cache.parts = std::move(parts);
        QHash<QString, Places> saved;
        for (int i = 0; i < soundKeys.size(); ++i) {
            Places places = cache.sounds.value(soundKeys[i]);
            addPlace(places, { target, entries[firstSound + i] });
            saved.insert(soundKeys[i], places);
        }
        cache.sounds = std::move(saved);
    }
    if (options.stats)
        *options.stats = stats;
    if (progress)
        progress(1.0);
    return true;
}

bool isProjectContainer(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) && file.read(9) == QByteArray("\x89WPRO\r\n\x1a\n", 9);
}

namespace {

    struct Parts {
        QVector<WpPart> list;
        explicit Parts(const WpChunk *chunk)
        {
            WpPart p {};
            for (uint32_t i = 0; chunk && wp_chunk_part(chunk, i, &p); ++i)
                list.append(p);
        }
        QByteArray bytes(int i) const
        {
            if (i >= list.size() || list[i].kind != BytesPart)
                return {};
            return QByteArray(static_cast<const char *>(list[i].data), qsizetype(list[i].len));
        }
        std::vector<double> numbers(int i) const
        {
            if (i >= list.size() || list[i].kind != NumbersPart)
                return {};
            const auto *v = static_cast<const double *>(list[i].data);
            return std::vector<double>(v, v + list[i].len);
        }
        QImage picture(int i) const
        {
            if (i >= list.size() || list[i].kind != PixelsPart)
                return {};
            const WpPart &p = list[i];
            if (p.a == 0 || p.b == 0 || p.a > 32767 || p.b > 32767)
                return {};
            QImage img(int(p.a), int(p.b), QImage::Format_ARGB32_Premultiplied);
            if (img.isNull())
                return {};
            const auto *from = static_cast<const char *>(p.data);
            for (uint32_t y = 0; y < p.b; ++y)
                std::memcpy(img.scanLine(int(y)), from + y * p.len, size_t(p.a) * 4);
            return img;
        }
    };

    struct Decoded {
        Drawing drawing;
        bool ok = false;
    };

    Decoded decodeChunk(const ChunkPtr &chunk)
    {
        Decoded result;
        if (!chunk)
            return result;
        const Parts parts(chunk.get());
        const auto points = parts.numbers(1), elements = parts.numbers(2);
        EmbeddedImages art = chunkImages();
        for (int i = 3; i < parts.list.size(); ++i)
            art.images.append(parts.picture(i));
        const QJsonDocument doc = QJsonDocument::fromJson(parts.bytes(0));
        if (!doc.isObject())
            return result;
        detail::Hooks hooks;
        hooks.pointsIn = &points;
        hooks.elementsIn = &elements;
        hooks.imagesIn = &art;
        const detail::ScopedHooks scope(hooks);
        result.drawing = drawingFromJson(doc.object());
        result.ok = true;
        return result;
    }

    Decoded decodeDrawing(const WpReader *reader, uint32_t index)
    {
        return decodeChunk(ChunkPtr(wp_reader_read(reader, index, nullptr), wp_chunk_free));
    }

    // "Layer: drawing" of every placeholder whose chunk could not be read.
    void findMissing(const QJsonValue &v, const QString &layer, const QHash<int, Decoded> &decoded,
        QStringList *out)
    {
        if (v.isArray()) {
            for (const auto &item : v.toArray())
                findMissing(item, layer, decoded, out);
        } else if (v.isObject()) {
            const QJsonObject o = v.toObject();
            if (o.contains("chunk")) {
                if (!decoded.value(o.value("chunk").toInt()).ok)
                    *out << tr("%1: drawing %2").arg(layer, o.value("name").toString());
                return;
            }
            const QString name = o.contains("type") ? o.value("name").toString() : layer;
            for (auto key : { "scene", "layers", "children", "drawings", "otherTimelines" })
                findMissing(o.value(key), name, decoded, out);
        }
    }

    void findChunks(const QJsonValue &v, QVector<int> *out)
    {
        if (v.isArray()) {
            for (const auto &item : v.toArray())
                findChunks(item, out);
        } else if (v.isObject()) {
            const QJsonObject o = v.toObject();
            if (o.contains("chunk"))
                out->append(o.value("chunk").toInt(-1));
            else
                for (auto key : { "scene", "layers", "children", "drawings", "otherTimelines" })
                    findChunks(o.value(key), out);
        }
    }

} // namespace

std::optional<Drawing> unpackDrawingState(const QByteArray &packed)
{
    uint64_t raw = 0;
    if (packed.size() <= qsizetype(sizeof raw))
        return {};
    std::memcpy(&raw, packed.constData(), sizeof raw);
    const Decoded d = decodeChunk(ChunkPtr(
        wp_chunk_unpack(reinterpret_cast<const uint8_t *>(packed.constData()) + sizeof raw,
            uint64_t(packed.size()) - sizeof raw, raw),
        wp_chunk_free));
    if (!d.ok)
        return {};
    return d.drawing;
}

std::unique_ptr<Scene> loadProject(const QString &path, SaveCache *cache, QStringList *missing,
    QString *error, const Progress &progress)
{
    const auto fail = [&](const QString &text) -> std::unique_ptr<Scene> {
        if (error)
            *error = text;
        return nullptr;
    };
    const QString source = QFileInfo(path).absoluteFilePath();
    WpError why {};
    const std::unique_ptr<WpReader, decltype(&wp_reader_free)> reader(
        wp_reader_open(source.toUtf8().constData(), &why), wp_reader_free);
    if (!reader)
        return fail(message(why));
    const uint32_t count = wp_reader_count(reader.get());
    if (count == 0)
        return fail(tr("The project is missing its layer list."));
    const ChunkPtr meta(wp_reader_read(reader.get(), count - 1, &why), wp_chunk_free);
    if (!meta)
        return fail(message(why));
    const Parts parts(meta.get());
    const QJsonObject project = QJsonDocument::fromJson(parts.bytes(0)).object();
    auto data = project.value("scene").toObject();
    if (!data.value("layers").isArray())
        return fail(tr("The project is missing its layer list."));

    detail::Sources sounds;
    QHash<QString, uint32_t> soundChunks;
    const auto files = project.value("soundFiles").toObject();
    QSet<uint32_t> used;
    for (auto it = files.begin(); it != files.end(); ++it) {
        QByteArray bytes;
        int part = 0;
        for (const auto &v : it.value().toArray()) {
            const auto i = uint32_t(v.toInt(-1));
            WpEntry entry {};
            if (i >= count - 1 || used.contains(i) || !wp_reader_entry(reader.get(), i, &entry)
                || entry.kind != SoundChunk || entry.raw > uint64_t(soundBlock + 1024))
                return fail(tr("The sound track is damaged."));
            used.insert(i);
            const ChunkPtr chunk(wp_reader_read(reader.get(), i, &why), wp_chunk_free);
            if (!chunk)
                return fail(message(why));
            const auto block = Parts(chunk.get()).bytes(0);
            if (block.isEmpty() || block.size() > soundBlock || bytes.size() + block.size() > UINT32_MAX)
                return fail(tr("Invalid sound size."));
            bytes.append(block);
            soundChunks.insert(it.key() + QString::number(part++), i);
        }
        auto audio = SoundSource::decode(std::move(bytes), error);
        if (!audio)
            return nullptr;
        if (audio->id != it.key())
            return fail(tr("The sound track is damaged."));
        sounds.insert(it.key(), audio);
    }

    // Pictures of the rest of the project.
    const auto points = parts.numbers(1), elements = parts.numbers(2);
    const QByteArray pictureList = parts.bytes(3);
    EmbeddedImages art = chunkImages();
    QVector<quint32> pictureChunks(pictureList.size() / 4);
    std::memcpy(pictureChunks.data(), pictureList.constData(), size_t(pictureChunks.size()) * 4);
    int damagedPictures = 0;
    for (quint32 i : std::as_const(pictureChunks)) {
        const ChunkPtr chunk(wp_reader_read(reader.get(), i, nullptr), wp_chunk_free);
        art.images.append(Parts(chunk.get()).picture(0));
        damagedPictures += art.images.last().isNull();
    }

    // The pieces of the 3D scenes. (Older files have none.)
    const QByteArray pieceList = parts.bytes(4);
    QVector<quint32> pieceChunks(pieceList.size() / 4);
    if (!pieceChunks.isEmpty())
        std::memcpy(pieceChunks.data(), pieceList.constData(), size_t(pieceChunks.size()) * 4);
    int damagedSpaces = 0;
    const auto piece = [&](int at) -> QByteArray {
        if (at < 0 || at >= pieceChunks.size() || pieceChunks[at] >= count)
            return {};
        const ChunkPtr chunk(
            wp_reader_read(reader.get(), pieceChunks[at], nullptr), wp_chunk_free);
        return Parts(chunk.get()).bytes(0);
    };
    // The parts of each scene loaded, to take them over at the next save.
    QHash<quint64, int> partChunks;

    // The drawings, on several threads.
    QVector<int> wanted;
    findChunks(project, &wanted);
    std::sort(wanted.begin(), wanted.end());
    wanted.erase(std::unique(wanted.begin(), wanted.end()), wanted.end());
    wanted.removeIf([&](int i) { return i < 0 || uint32_t(i) >= count; });
    QHash<int, Decoded> decoded;
    const int window = 8 * detail::codecPool()->maxThreadCount();
    for (int first = 0; first < wanted.size(); first += window) {
        if (progress && !progress(double(first) / double(wanted.size())))
            return fail(tr("Cancelled."));
        const auto batch = wanted.mid(first, window);
        const auto results = QtConcurrent::blockingMapped<QList<Decoded>>(detail::codecPool(),
            batch, [&](int i) { return decodeDrawing(reader.get(), uint32_t(i)); });
        for (int i = 0; i < batch.size(); ++i)
            decoded.insert(batch[i], results[i]);
    }

    QStringList lost;
    findMissing(project, {}, decoded, &lost);
    if (damagedPictures)
        lost << QCoreApplication::translate(
            "wp::io", "%n mask or colour model picture(s)", "", damagedPictures);

    detail::mapSources(data, QFileInfo(path).absoluteDir(), false);
    QJsonObject whole = project;
    whole["scene"] = data;
    std::unique_ptr<Scene> scene;
    {
        detail::Hooks hooks;
        hooks.pointsIn = &points;
        hooks.elementsIn = &elements;
        hooks.imagesIn = &art;
        hooks.soundIn = &sounds;
        hooks.drawingIn = [&](const QJsonObject &o) {
            Drawing d = decoded.value(o.value("chunk").toInt(-1)).drawing;
            d.name = o.value("name").toString();
            return d;
        };
        hooks.spaceIn = [&](const QJsonObject &o) {
            QVector<QByteArray> blocks;
            QVector<int> at;
            for (const QJsonValue &v : o.value("parts").toArray()) {
                at.append(v.toInt(-1));
                blocks.append(piece(at.last()));
            }
            auto space = Scene3D::loadParts(piece(o.value("state").toInt(-1)), blocks);
            if (!space) {
                ++damagedSpaces;
                return space;
            }
            const QVector<quint64> names = space->partNames();
            if (names.size() == at.size())
                for (int i = 0; i < names.size(); ++i)
                    partChunks.insert(names[i], int(pieceChunks.value(at[i])));
            return space;
        };
        const detail::ScopedHooks scope(hooks);
        scene = sceneFromJson(whole, error);
    }
    if (!scene)
        return nullptr;
    if (damagedSpaces)
        lost << QCoreApplication::translate("wp::io", "%n 3D layer(s)", "", damagedSpaces);
    // A state that cannot be read is only history: left out without a word.
    for (const QJsonValue &v : project.value("history").toArray()) {
        const QJsonObject o = v.toObject();
        const int i = o.value("chunk").toInt(-1);
        if (i < 0 || uint32_t(i) >= count - 1)
            continue;
        const ChunkPtr chunk(wp_reader_read(reader.get(), uint32_t(i), nullptr), wp_chunk_free);
        const QByteArray bytes = Parts(chunk.get()).bytes(0);
        const QString timeline = o.value("timeline").toString();
        const auto other = scene->otherTimelines.find(timeline);
        Scene *into = timeline == scene->timelineName ? scene.get()
            : other != scene->otherTimelines.end()    ? other->second.get()
                                                      : nullptr;
        if (into && !bytes.isEmpty())
            into->history.states.append(std::make_shared<const DrawingState>(bytes,
                idFromString(o.value("layer").toString()), o.value("name").toString(),
                qint64(o.value("when").toDouble()), history::newId()));
    }

    // The next save can take every drawing over from this file.
    if (cache) {
        cache->clear();
        auto &c = cache->data();
        const QMutexLocker lock(&c.mutex);
        const auto place = [&](uint32_t i) {
            Place p { source, {} };
            wp_reader_entry(reader.get(), i, &p.entry);
            return p;
        };
        for (auto it = soundChunks.cbegin(); it != soundChunks.cend(); ++it)
            c.sounds.insert(it.key(), { place(*it) });
        for (auto it = decoded.cbegin(); it != decoded.cend(); ++it) {
            if (!it->ok)
                continue;
            // The scene's copy shares this data.
            SavedDrawing s = remember(it->drawing);
            s.places = { place(uint32_t(it.key())) };
            c.drawings.insert(signature(it->drawing, s.images), std::move(s));
        }
        for (int i = 0; i < art.images.size(); ++i)
            if (!art.images[i].isNull())
                c.pictures.insert(art.images[i].cacheKey(), { place(pictureChunks[i]) });
        for (auto it = partChunks.cbegin(); it != partChunks.cend(); ++it)
            c.parts.insert(it.key(), { place(uint32_t(it.value())) });
    }
    if (missing)
        *missing = lost;
    else if (!lost.isEmpty())
        return fail(tr("The file is damaged: %1").arg(lost.join(QStringLiteral(", "))));
    if (progress)
        progress(1.0);
    return scene;
}

} // namespace wp::io
