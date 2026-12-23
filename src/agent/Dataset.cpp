#include "agent/Dataset.h"

#include "core/Scene.h"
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
#include <QSet>
#include <QTemporaryDir>
#include <QUuid>

#include <algorithm>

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
    // Removes personal data from one dataset. Only free text is rewritten, never
    // keys, ids, colours, exposure or drawing names, and every part of the
    // export uses the same identifiers.
    class Scrubber {
    public:
        Scrubber()
        {
            for (const auto &id : { qEnvironmentVariable("USER"), qEnvironmentVariable("USERNAME"),
                     QSysInfo::machineHostName(), QDir::home().dirName() })
                add(id);
        }
        // Names typed into the project are removed from other text too.
        void learn(const QJsonObject &project)
        {
            learnScene(project["scene"].toObject());
        }
        QString text(QString s) const
        {
            static const QRegularExpression whole(R"(^\s*(?:[a-zA-Z]:[\\/]|\\\\|file:|/[^\s/]))");
            if (s.size() <= 4096 && whole.match(s).hasMatch())
                return "[path]";
            // Inside a sentence a path may hold spaces, so drop the rest of the line.
            static const QRegularExpression inside(
                R"((?:(?<![a-zA-Z0-9])[a-zA-Z]:[\\/]|\\\\|(?<![a-zA-Z0-9])file:|(?<![^\s"'=(\[])/(?=[^\s/]))[^"\r\n]*)");
            s.replace(inside, "[path]");
            for (const auto &id : m_ids)
                s.replace(QRegularExpression(
                              R"((?<![\p{L}\p{N}]))" + QRegularExpression::escape(id)
                                  + R"((?![\p{L}\p{N}]))",
                              QRegularExpression::CaseInsensitiveOption
                                  | QRegularExpression::UseUnicodePropertiesOption),
                    "[private]");
            return s;
        }
        // A journal line. Command words and ids stay, so the log still reads.
        QString action(const QString &line) const
        {
            if (line.startsWith("note "))
                return "note " + text(line.mid(5));
            if (line.startsWith("wpl ")) {
                auto scripts = QJsonDocument::fromJson(line.mid(4).toUtf8()).array();
                for (int i = 0; i < scripts.size(); ++i) {
                    auto commands = scripts[i].toString().split('\n');
                    for (auto &c : commands)
                        c = afterWord(c, 0);
                    scripts[i] = commands.join('\n');
                }
                return "wpl "
                    + QString::fromUtf8(QJsonDocument(scripts).toJson(QJsonDocument::Compact));
            }
            if (line.startsWith("set "))
                return afterWord(line, 4);
            return line;
        }
        QJsonObject project(QJsonObject root) const
        {
            root["scene"] = scene(root["scene"].toObject());
            return root;
        }

    private:
        void add(const QString &id)
        {
            const auto name = id.trimmed();
            if (name.size() < 3 || m_ids.contains(name, Qt::CaseInsensitive))
                return;
            m_ids.append(name);
            // Longest first: "Ann Lee" before "Ann".
            std::stable_sort(m_ids.begin(), m_ids.end(),
                [](const QString &a, const QString &b) { return a.size() > b.size(); });
        }
        void learnScene(const QJsonObject &o)
        {
            add(o["cut"].toObject()["artist"].toString());
            for (auto layer : o["layers"].toArray())
                learnLayer(layer.toObject());
            for (auto timeline : o["otherTimelines"].toArray())
                learnScene(timeline.toObject());
        }
        void learnLayer(const QJsonObject &o)
        {
            add(o["correction"].toObject()["author"].toString());
            for (auto child : o["children"].toArray())
                learnLayer(child.toObject());
        }
        // Keeps the text up to the first space at or after `from`.
        QString afterWord(const QString &line, int from) const
        {
            const auto space = line.indexOf(' ', from);
            return space < 0 ? line : line.left(space + 1) + text(line.mid(space + 1));
        }
        void field(QJsonObject &o, const char *key) const
        {
            if (o[key].isString())
                o[key] = text(o[key].toString());
        }
        template <class F> static void each(QJsonObject &o, const char *key, F change)
        {
            if (!o.contains(key))
                return;
            auto items = o[key].toArray();
            for (int i = 0; i < items.size(); ++i) {
                auto item = items[i].toObject();
                change(item);
                items[i] = item;
            }
            o[key] = items;
        }
        template <class F> static void child(QJsonObject &o, const char *key, F change)
        {
            if (!o[key].isObject())
                return;
            auto item = o[key].toObject();
            change(item);
            o[key] = item;
        }
        void art(QJsonObject &o) const
        {
            each(o, "fills", [this](QJsonObject &fill) {
                child(fill, "textSource", [this](QJsonObject &source) {
                    field(source, "text");
                    field(source, "ruby");
                });
            });
        }
        void params(QJsonObject &o) const
        {
            child(o, "params", [this](QJsonObject &values) {
                for (const auto &key : values.keys())
                    if (values[key].isString())
                        values[key] = text(values[key].toString());
            });
        }
        void mask(QJsonObject &o) const
        {
            child(o, "mask",
                [this](QJsonObject &m) { child(m, "art", [this](QJsonObject &a) { art(a); }); });
        }
        QJsonObject scene(QJsonObject o) const
        {
            o.remove("fileSource");
            field(o, "name");
            field(o, "timelineName");
            const auto named = [this](QJsonObject &item) { field(item, "name"); };
            each(o, "palettes", [&](QJsonObject &palette) {
                named(palette);
                each(palette, "swatches", named);
            });
            each(o, "guides", named);
            child(o, "colourModel", named);
            child(o, "cut", [this](QJsonObject &cut) {
                for (auto key : { "title", "episode", "part", "scene", "cut" })
                    field(cut, key);
                cut["artist"] = QString();
                cut["memo"] = QString();
            });
            child(o, "timesheet", [](QJsonObject &sheet) {
                sheet["dialogue"] = QJsonArray();
                sheet["camera"] = QJsonObject();
                sheet["memos"] = QJsonObject();
            });
            each(o, "layers", [this](QJsonObject &l) { layer(l); });
            QSet<QString> used { o["timelineName"].toString() };
            each(o, "otherTimelines", [&](QJsonObject &timeline) {
                timeline = scene(timeline);
                // Two private names become the same text, but names must differ.
                const QString name = timeline["timelineName"].toString();
                QString unique = name;
                for (int i = 2; used.contains(unique); ++i)
                    unique = name + ' ' + QString::number(i);
                used.insert(unique);
                timeline["timelineName"] = unique;
            });
            return o;
        }
        void layer(QJsonObject &o) const
        {
            o.remove("fileSource");
            o.remove("cellNotes"); // Timesheet text
            field(o, "name");
            child(o, "correction", [this](QJsonObject &c) {
                c["author"] = QString();
                field(c, "customRole");
            });
            child(o, "generator", [this](QJsonObject &g) { params(g); });
            each(o, "effects", [this](QJsonObject &effect) {
                params(effect);
                mask(effect);
            });
            mask(o);
            each(o, "subLayers", [this](QJsonObject &sub) { field(sub, "name"); });
            each(o, "drawings", [this](QJsonObject &drawing) {
                each(drawing, "art", [this](QJsonObject &a) { art(a); });
                child(drawing, "sub", [this](QJsonObject &sub) {
                    for (const auto &key : sub.keys())
                        child(sub, key.toLatin1().constData(), [this](QJsonObject &a) { art(a); });
                });
                each(drawing, "references", [this](QJsonObject &ref) { field(ref, "label"); });
            });
            each(o, "children", [this](QJsonObject &c) { layer(c); });
        }

        QStringList m_ids;
    };

    // Layers, drawings and timing of a project: scrubbing must not change them.
    QStringList shape(const QJsonObject &project)
    {
        QStringList out;
        const auto scene = io::sceneFromJson(project, nullptr);
        if (!scene)
            return out;
        const auto visit = [&out](const Scene &s) {
            s.forEachLayer([&out](Layer *l) {
                QString line = QString::number(l->uid);
                for (const auto &[name, drawing] : l->drawings)
                    line += QChar(0x1f) + name;
                line += QChar(0x1e);
                for (const auto &name : l->exposure)
                    line += QChar(0x1f) + name;
                out.append(line);
            });
        };
        visit(*scene);
        for (const auto &[name, other] : scene->otherTimelines)
            visit(*other);
        out.sort();
        out.prepend(QString::number(scene->otherTimelines.size()));
        return out;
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

bool exportDataset(const Store &store, const QString &folder, const QString &lesson, int rating,
    const io::Progress &progress)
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
    const auto find = [&store](const QByteArray &id) { return store.picture(id); };
    const int count = store.count();
    const auto going = [&progress](double part) { return !progress || progress(part); };
    // A first pass finds the names to remove, before anything is written.
    Scrubber scrub;
    {
        Replay first(find);
        for (int n = 1; n <= count; ++n) {
            auto step = store.read(n);
            if (!going(.3 * (n - 1) / count) || !first.apply(step))
                return false;
            if (step.checkpoint || n == count)
                scrub.learn(QJsonDocument::fromJson(first.project()).object());
        }
    }
    const QString title = scrub.text(lesson).replace('\n', ' ').replace('\r', ' ');
    Replay replay(find);
    QByteArray pen, log, notes;
    QJsonArray labels;
    qint64 total = 0;
    int finalUndo = store.read(store.count()).undo;
    QJsonObject meta { { "id", QUuid::createUuid().toString(QUuid::Id128) },
        { "lesson", title }, { "title", title }, { "rating", rating },
        { "created", store.created() }, { "consent", 1 },
        { "app", QCoreApplication::applicationVersion() }, { "brushFormat", 1 },
        { "licence", "private" }, { "penFormat", "QDataStream Qt_6_5" } };
    for (int n = 1; n <= store.count(); ++n) {
        QString phase;
        auto step = store.read(n, &phase);
        if (!going(.3 + .65 * (n - 1) / count) || !replay.apply(step))
            return false;
        total += step.ms;
        auto num = QString("%1").arg(n, 6, 10, QChar('0'));
        if (step.checkpoint || n == store.count()) {
            const auto original = QJsonDocument::fromJson(replay.project()).object();
            const auto state = scrub.project(original);
            const auto before = shape(original);
            if (before.isEmpty() || shape(state) != before)
                return false;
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
        const QString text = scrub.action(step.action).replace('\n', ' ').replace('\r', ' ');
        if (text.startsWith("note "))
            notes += QByteArray::number(n) + " " + text.mid(5).toUtf8() + "\n";
        log += QByteArray::number(step.ms) + (step.ai ? " a " : " u ") + text.toUtf8() + "\n";
        QJsonObject label { { "step", n }, { "frame", step.frame + 1 }, { "phase", phase },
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
        || !put("checksums.json", json(checks)) || !validateDataset(tmp.path()) || !going(1.))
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
    qint64 drawing = 0;
    if (!step.pen.isEmpty()) {
        auto samples = Journal::decode(step.pen);
        if (!samples.isEmpty())
            drawing = samples.last().timestampMs - samples.first().timestampMs;
    }
    if (step.ai)
        delay = qMax(delay, drawing);
    // The recorded gap includes breaks and pauses: keep only a short wait.
    delay = qMin(delay, drawing + 5000);
    return int(qBound<qint64>(
        qint64(1), mode == 1 ? qMin<qint64>(500, delay / 4) : delay, qint64(3600000)));
}

bool exportReplay(
    const Store &store, const QString &path, int mode, const io::Progress &progress)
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
    double done = 0;
    const auto stopped = [&] { return progress && !progress(done); };
    pipe.setCancellation(stopped);
    QSize size;
    for (int i = 1; i <= store.count(); ++i) {
        auto step = store.read(i);
        done = double(i - 1) / store.count();
        if (stopped() || !replay.apply(step))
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
            if (stopped() || !pipe.writeFrame(frame))
                return false;
    }
    return pipe.finish() && !stopped() && QFile::rename(output, path);
}
}
