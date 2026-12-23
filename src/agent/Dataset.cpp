#include "agent/Dataset.h"

#include "io/ProjectIO.h"
#include "io/export/ExportWriters.h"
#include "render/Renderer.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLibrary>
#include <QPainter>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QUuid>

namespace wp::agent {
namespace {
    QByteArray json(QJsonObject o)
    {
        return QJsonDocument(o).toJson(QJsonDocument::Compact);
    }
    QByteArray read(const QString &path)
    {
        QFile file(path);
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    }
    QString clean(QString s)
    {
        static const QRegularExpression path(R"((?:[a-zA-Z]:[\\/]|[/\\]|file:)[^\s"]*)");
        s.replace(path, "[path]");
        static const QStringList ids = { qEnvironmentVariable("USER"),
            qEnvironmentVariable("USERNAME"), QSysInfo::machineHostName(), QDir::home().dirName() };
        for (auto &id : ids)
            if (!id.isEmpty())
                s.replace(id, "[private]", Qt::CaseInsensitive);
        return s.replace('\n', ' ').replace('\r', ' ');
    }
    QJsonValue scrub(QJsonValue v)
    {
        if (v.isObject()) {
            auto o = v.toObject();
            o.remove("fileSource");
            QJsonObject out;
            for (auto i = o.begin(); i != o.end(); ++i)
                out[clean(i.key())] = scrub(i.value());
            return out;
        }
        if (v.isArray()) {
            QJsonArray a;
            for (auto x : v.toArray())
                a.append(scrub(x));
            return a;
        }
        if (v.isString()) {
            const auto s = v.toString();
            if (s.startsWith("iVBORw0KGgo")
                && QImage::fromData(QByteArray::fromBase64(s.toLatin1()), "PNG").size().isValid())
                return v;
            return clean(s);
        }
        return v;
    }
    QString sha(QByteArray b)
    {
        return QString::fromLatin1(QCryptographicHash::hash(b, QCryptographicHash::Sha256).toHex());
    }

    // Optional runtime codec. Keep an explicitly named raw stream if unavailable.
    QByteArray compressPen(const QByteArray &bytes)
    {
        QLibrary lib("zstd");
        using Bound = size_t (*)(size_t);
        using Compress = size_t (*)(void *, size_t, const void *, size_t, int);
        auto bound = reinterpret_cast<Bound>(lib.resolve("ZSTD_compressBound"));
        auto compress = reinterpret_cast<Compress>(lib.resolve("ZSTD_compress"));
        if (!bound || !compress)
            return { };
        QByteArray result(bound(bytes.size()), Qt::Uninitialized);
        auto written = compress(result.data(), result.size(), bytes.constData(), bytes.size(), 3);
        if (written > size_t(result.size()))
            return { };
        result.resize(written);
        return result;
    }
}
bool validateDataset(const QString &folder)
{
    QDir dir(folder);
    auto checks = QJsonDocument::fromJson(read(dir.filePath("checksums.json"))).object();
    for (auto name : { "manifest.jsonl", "meta.json", "start.wpro", "end.wpro", "labels.json",
             "log.wpl", "notes.wpl" })
        if (!checks.contains(name))
            return false;
    if (!checks.contains("pen.bin.zst") && !checks.contains("pen.bin"))
        return false;
    for (auto i = checks.begin(); i != checks.end(); ++i) {
        const auto name = i.key();
        QFileInfo file(dir.filePath(name));
        if (name.contains("..") || name.contains('\\') || name.contains(':') || name.startsWith('/')
            || !file.isFile() || file.isSymLink()
            || !file.canonicalFilePath().startsWith(dir.canonicalPath() + "/")
            || sha(read(file.filePath())) != i.value().toString())
            return false;
    }
    auto meta = QJsonDocument::fromJson(read(dir.filePath("meta.json"))).object();
    auto labels = QJsonDocument::fromJson(read(dir.filePath("labels.json"))).array();
    return meta["consent"].toInt() == 1 && !meta["created"].toString().isEmpty()
        && !labels.isEmpty() && labels.size() == read(dir.filePath("log.wpl")).count('\n')
        && io::loadScene(dir.filePath("start.wpro")) && io::loadScene(dir.filePath("end.wpro"));
}

bool exportDataset(const Store &store, const QString &folder, const QString &lesson, int rating)
{
    if (store.count() < 1 || rating < 1 || rating > 5 || QFileInfo::exists(folder))
        return false;
    QTemporaryDir tmp(QFileInfo(folder).absolutePath() + "/.wp-XXXXXX");
    if (!tmp.isValid())
        return false;
    QDir dir(tmp.path());
    if (!dir.mkdir("snaps") || !dir.mkdir("full"))
        return false;
    QJsonObject checks;
    auto put = [&](QString name, QByteArray bytes) {
        QFile file(dir.filePath(name));
        if (!file.open(QIODevice::WriteOnly | QIODevice::NewOnly)
            || file.write(bytes) != bytes.size() || !file.flush())
            return false;
        checks[name] = sha(bytes);
        return true;
    };
    Replay replay([&store](const QByteArray &id) { return store.picture(id); });
    QByteArray pen, log, notes;
    QJsonArray labels;
    qint64 total = 0;
    int finalUndo = store.read(store.count()).undo;
    QJsonObject meta { { "id", QUuid::createUuid().toString(QUuid::Id128) },
        { "lesson", clean(lesson) }, { "title", clean(lesson) }, { "rating", rating },
        { "created", store.created() }, { "consent", 1 },
        { "app", QCoreApplication::applicationVersion() }, { "brushFormat", 1 },
        { "licence", "private" }, { "penFormat", "QDataStream Qt_6_5" } };
    for (int n = 1; n <= store.count(); ++n) {
        QString phase;
        auto step = store.read(n, &phase);
        if (!replay.apply(step))
            return false;
        total += step.ms;
        auto num = QString("%1").arg(n, 6, 10, QChar('0'));
        if (step.checkpoint || n == store.count()) {
            auto state = scrub(QJsonDocument::fromJson(replay.project()).object()).toObject();
            auto bytes = json(state);
            auto scene = state["scene"].toObject();
            for (auto k : { "width", "height", "fps" })
                meta[k] = scene.value(k);
            if (n == 1 && !put("start.wpro", bytes))
                return false;
            if (n == store.count() && !put("end.wpro", bytes))
                return false;
            if (n > 1 && n < store.count() && !put("full/" + num + ".wpro", bytes))
                return false;
        }
        if (!step.pen.isEmpty() || step.checkpoint) {
            // In a fast scripted batch only some strokes have a picture.
            auto image = store.snapshot(n);
            if (image.isEmpty() && (step.checkpoint || store.hasSnapshot(n)))
                return false;
            auto file = (step.checkpoint ? "full/" : "snaps/") + num
                + (image.startsWith("RIFF") ? ".webp" : ".png");
            if (!image.isEmpty() && !put(file, image))
                return false;
        }
        QString text = clean(step.action);
        if (text.startsWith("note "))
            notes += QByteArray::number(n) + " " + text.mid(5).toUtf8() + "\n";
        log += QByteArray::number(step.ms) + (step.ai ? " a " : " u ") + text.toUtf8() + "\n";
        QJsonObject label { { "step", n }, { "frame", step.frame + 1 }, { "phase", clean(phase) },
            { "undoIndex", step.undo }, { "offset", pen.size() }, { "bytes", step.pen.size() } };
        if (step.undo > finalUndo)
            label["kept"] = false;
        labels.append(label);
        pen += step.pen;
    }
    meta["hours"] = total / 3600000.;
    auto compressed = compressPen(pen);
    if (!(compressed.isEmpty() ? put("pen.bin", pen) : put("pen.bin.zst", compressed))
        || !put("log.wpl", log) || !put("notes.wpl", notes)
        || !put("labels.json", QJsonDocument(labels).toJson(QJsonDocument::Compact))
        || !put("meta.json", json(meta)) || !put("manifest.jsonl", json(meta) + "\n")
        || !put("checksums.json", json(checks)) || !validateDataset(tmp.path()))
        return false;
    if (!QDir().rename(tmp.path(), folder))
        return false;
    tmp.setAutoRemove(false);
    return true;
}

QImage replayImage(const Replay &state, const Step &step, bool cursor)
{
    if (state.number() != step.number)
        return { };
    auto scene = state.scene(step.frame);
    if (!scene || step.frame < 0 || step.frame >= scene->frameCount)
        return { };
    auto image = Renderer::renderFrame(*scene, step.frame);
    if (cursor && !step.pen.isEmpty()) {
        auto points = Journal::decode(step.pen);
        if (!points.isEmpty()) {
            auto p = scene->cameraToOutput(step.frame).map(points.last().stagePos);
            QPainter painter(&image);
            painter.setPen(QPen(Qt::white, 4));
            painter.drawEllipse(p, 8., 8.);
            painter.setPen(QPen(Qt::black, 2));
            painter.drawEllipse(p, 8., 8.);
        }
    }
    return image;
}

int replayDelay(const Step &step, int mode)
{
    if (mode == 2)
        return 125;
    auto delay = step.ms;
    if (step.ai && !step.pen.isEmpty()) {
        auto samples = Journal::decode(step.pen);
        if (!samples.isEmpty())
            delay = qMax(delay, samples.last().timestampMs - samples.first().timestampMs);
    }
    return int(qBound<qint64>(
        qint64(1), mode == 1 ? qMin<qint64>(500, delay / 4) : delay, qint64(3600000)));
}

bool exportReplay(const Store &store, const QString &path, int mode)
{
    const auto ffmpeg = io::findFfmpeg();
    if (ffmpeg.isEmpty() || !store.count() || QFileInfo::exists(path))
        return false;
    QTemporaryDir tmp(QFileInfo(path).absolutePath() + "/.wp-XXXXXX");
    if (!tmp.isValid())
        return false;
    auto output = tmp.filePath("video.mkv");
    Replay replay([&store](const QByteArray &id) { return store.picture(id); });
    io::FfmpegPipe pipe;
    QSize size;
    for (int i = 1; i <= store.count(); ++i) {
        auto step = store.read(i);
        if (!replay.apply(step))
            return false;
        auto frame = replayImage(replay, step, false);
        if (frame.isNull())
            return false;
        if (i == 1) {
            size = frame.size();
            if (!pipe.start(ffmpeg,
                    { "-v", "error", "-f", "rawvideo", "-pix_fmt", "rgba", "-s",
                        QString("%1x%2").arg(size.width()).arg(size.height()), "-r", "24", "-i",
                        "pipe:0", "-c:v", "ffv1", output }))
                return false;
        }
        if (frame.size() != size)
            return false;
        int frames = i == store.count()
            ? 1
            : qMax(1, qRound(24 * replayDelay(store.read(i + 1), mode) / 1000.));
        while (frames--)
            if (!pipe.writeFrame(frame))
                return false;
    }
    return pipe.finish() && QFile::rename(output, path);
}
}
