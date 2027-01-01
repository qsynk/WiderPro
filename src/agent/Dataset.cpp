#include "agent/Dataset.h"

#include "core/Scene.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLibrary>
#include <QRegularExpression>
#include <QSet>
#include <QStorageInfo>
#include <QTemporaryDir>
#include <QUuid>

#include <algorithm>

namespace wp::agent {
namespace {
    QByteArray json(QJsonObject o)
    {
        return QJsonDocument(o).toJson(QJsonDocument::Compact);
    }
    QByteArray contentsOf(const QString &path)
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
                    // A balloon's description has its words too.
                    child(source, "desc", [this](QJsonObject &desc) { field(desc, "text"); });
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
    // Read from the text, so that no picture is decoded for it.
    void shapeOfLayers(const QJsonArray &layers, QStringList &out)
    {
        for (const auto &v : layers) {
            const auto layer = v.toObject();
            QString line = layer["uid"].toString();
            for (const auto &drawing : layer["drawings"].toArray())
                line += QChar(0x1f) + drawing.toObject()["name"].toString();
            line += QChar(0x1e)
                + QString::fromUtf8(
                    QJsonDocument(layer["exposure"].toArray()).toJson(QJsonDocument::Compact));
            out.append(line);
            shapeOfLayers(layer["children"].toArray(), out);
        }
    }
    QStringList shape(const QJsonObject &project)
    {
        QStringList out;
        const auto scene = project["scene"].toObject();
        if (!scene["layers"].isArray())
            return out;
        shapeOfLayers(scene["layers"].toArray(), out);
        const auto others = scene["otherTimelines"].toArray();
        for (const auto &other : others)
            shapeOfLayers(other.toObject()["layers"].toArray(), out);
        out.sort();
        out.prepend(QString::number(others.size()));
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
    auto checks = QJsonDocument::fromJson(contentsOf(dir.filePath("checksums.json"))).object();
    for (auto name : { "manifest.jsonl", "meta.json", "start.wpro", "end.wpro", "labels.json",
             "log.wpl", "notes.wpl" })
        if (!checks.contains(name))
            return false;
    if (!checks.contains("pen.bin.zst") && !checks.contains("pen.bin"))
        return false;
    for (auto i = checks.begin(); i != checks.end(); ++i) {
        const auto name = i.key();
        QFileInfo info(dir.filePath(name));
        if (name.contains("..") || name.contains('\\') || name.contains(':') || name.startsWith('/')
            || !info.isFile() || info.isSymLink()
            || !info.canonicalFilePath().startsWith(dir.canonicalPath() + "/"))
            return false;
        QFile file(info.filePath());
        QCryptographicHash hash(QCryptographicHash::Sha256);
        if (!file.open(QIODevice::ReadOnly) || !hash.addData(&file)
            || QString::fromLatin1(hash.result().toHex()) != i.value().toString())
            return false;
    }
    auto meta = QJsonDocument::fromJson(contentsOf(dir.filePath("meta.json"))).object();
    auto labels = QJsonDocument::fromJson(contentsOf(dir.filePath("labels.json"))).array();
    return meta["consent"].toInt() == 1 && !meta["created"].toString().isEmpty()
        && !labels.isEmpty() && labels.size() == contentsOf(dir.filePath("log.wpl")).count('\n')
        && io::loadScene(dir.filePath("start.wpro")) && io::loadScene(dir.filePath("end.wpro"));
}

QString freeFolderName(const QString &folder)
{
    QString name = folder;
    for (int n = 2; QFileInfo::exists(name); ++n)
        name = folder + " " + QString::number(n);
    return name;
}

namespace {
    QString said(const char *text)
    {
        return QCoreApplication::translate("wp::Dataset", text);
    }

    // A file of the dataset that is written piece by piece.
    class Out {
    public:
        bool open(const QDir &dir, const QString &name)
        {
            m_name = name;
            m_file.setFileName(dir.filePath(name));
            return m_file.open(QIODevice::WriteOnly | QIODevice::NewOnly);
        }
        bool add(const QByteArray &bytes)
        {
            m_hash.addData(bytes);
            m_size += bytes.size();
            return m_file.write(bytes) == bytes.size();
        }
        qint64 size() const { return m_size; } // Without asking the disk
        bool close(QJsonObject &checks)
        {
            const bool ok = m_file.flush();
            m_file.close();
            checks[m_name] = QString::fromLatin1(m_hash.result().toHex());
            return ok;
        }
        QString path() const { return m_file.fileName(); }
        QString reason() const { return m_file.errorString(); }

    private:
        QString m_name;
        QFile m_file;
        qint64 m_size = 0;
        QCryptographicHash m_hash { QCryptographicHash::Sha256 };
    };

    // Goes through the steps that can be read. A step that cannot is listed,
    // and so is everything after it up to the next complete copy of the
    // project, because only there the state is known again.
    bool walk(const Store &store, Replay &replay, QStringList *leftOut,
        const std::function<bool(const Step &, const QString &)> &take)
    {
        int next = 1, brokenAt = 0;
        const auto lost = [leftOut](int from, int to, const QString &why) {
            if (!leftOut || to < from)
                return;
            leftOut->append(from == to ? said("step %1: %2").arg(from).arg(why)
                                       : said("steps %1 to %2: %3").arg(from).arg(to).arg(why));
        };
        QString why;
        bool stopped = false;
        const bool read = store.forEach(1, [&](const Step &step, const QString &phase, bool whole) {
            if (step.number > next && !brokenAt) {
                brokenAt = next;
                why = said("missing from the recording");
            }
            next = step.number + 1;
            if (whole && (!brokenAt || step.checkpoint) && replay.applyChange(step)) {
                if (brokenAt)
                    lost(brokenAt, step.number - 1, why);
                brokenAt = 0;
                stopped = !take(step, phase);
                return !stopped;
            }
            if (!brokenAt) {
                brokenAt = step.number;
                why = whole ? said("does not fit the steps before it") : said("damaged");
            }
            return true;
        });
        if (brokenAt)
            lost(brokenAt, next - 1, why);
        return read && !stopped;
    }
}

bool exportDataset(const Store &store, const QString &folder, const QString &lesson, int rating,
    const io::Progress &progress, DatasetResult *result)
{
    DatasetResult unused;
    DatasetResult &report = result ? *result : unused;
    report = {};
    const QString parent = QFileInfo(folder).absolutePath();
    const auto fail = [&](const QString &message) {
        const QStorageInfo disk(parent);
        report.error = message;
        if (disk.isValid())
            report.error += "\n" + said("Free space there: %1 MB").arg(disk.bytesAvailable() / (1024 * 1024));
        return false;
    };
    const int count = store.count();
    if (count < 1)
        return fail(said("The recording cannot be opened or holds no steps."));
    if (rating < 1 || rating > 5)
        return fail(said("The rating must be between 1 and 5."));
    if (QFileInfo::exists(folder))
        return fail(said("The folder exists already: %1").arg(QDir::toNativeSeparators(folder)));
    QTemporaryDir tmp(parent + "/.wp-XXXXXX");
    if (!tmp.isValid())
        return fail(said("No folder can be made in %1: %2")
                .arg(QDir::toNativeSeparators(parent), tmp.errorString()));
    QDir dir(tmp.path());
    if (!dir.mkdir("snaps") || !dir.mkdir("full"))
        return fail(said("No folder can be made in %1").arg(QDir::toNativeSeparators(parent)));
    QJsonObject checks;
    int at = 0; // The step being written, for messages
    const auto cannotWrite = [&](const QString &name, const QString &reason) {
        return fail(said("Step %1: %2 could not be written: %3")
                .arg(at)
                .arg(QDir::toNativeSeparators(QDir(parent).filePath(name)), reason));
    };
    const auto put = [&](const QString &name, const QByteArray &bytes) {
        Out out;
        return (out.open(dir, name) && out.add(bytes) && out.close(checks))
            || cannotWrite(name, out.reason());
    };
    const auto find = [&store](const QByteArray &id) { return store.picture(id); };
    const auto going = [&progress](double part) { return !progress || progress(part); };

    // A first pass finds the names to remove, before anything is written.
    Scrubber scrub;
    int last = 0, finalUndo = 0;
    bool cancelled = false;
    {
        Replay first(find);
        quint64 revision = 0;
        const bool read = walk(store, first, &report.leftOut, [&](const Step &step, const QString &) {
            if (last % 512 == 0 && !going(.3 * step.number / count))
                return !(cancelled = true);
            if (!last || first.outlineRevision() != revision) {
                revision = first.outlineRevision();
                scrub.learn(QJsonDocument::fromJson(first.outline()).object());
            }
            last = step.number;
            finalUndo = step.undo;
            return true;
        });
        if (cancelled)
            return false;
        if (!read)
            return fail(said("The recording could not be read."));
        if (!last)
            return fail(said("No step of the recording can be read.\n%1").arg(report.leftOut.value(0)));
    }
    const QString title = scrub.text(lesson).replace('\n', ' ').replace('\r', ' ');
    QJsonObject meta { { "id", QUuid::createUuid().toString(QUuid::Id128) },
        { "lesson", title }, { "title", title }, { "rating", rating },
        { "created", store.created() }, { "consent", 1 },
        { "app", QCoreApplication::applicationVersion() }, { "brushFormat", 1 },
        { "licence", "private" }, { "penFormat", "QDataStream Qt_6_5" } };

    // The state now, with personal data removed.
    const auto projectText = [&](const Replay &replay, QByteArray *bytes) {
        const auto original = QJsonDocument::fromJson(replay.project()).object();
        const auto state = scrub.project(original);
        const auto before = shape(original);
        if (before.isEmpty() || shape(state) != before)
            return fail(said("Step %1: the project of this step could not be prepared.").arg(at));
        const auto scene = state["scene"].toObject();
        for (auto k : { "width", "height", "fps" })
            meta[k] = scene.value(k);
        *bytes = json(state);
        return true;
    };

    Out pen, log, notes, labels;
    for (auto [file, name] : { std::pair(&pen, "pen.bin"), std::pair(&log, "log.wpl"),
             std::pair(&notes, "notes.wpl"), std::pair(&labels, "labels.json") })
        if (!file->open(dir, name))
            return cannotWrite(name, file->reason());
    if (!labels.add("["))
        return cannotWrite("labels.json", labels.reason());
    Replay replay(find);
    qint64 total = 0;
    int first = 0;
    const bool read = walk(store, replay, nullptr, [&](const Step &step, const QString &phase) {
        const int n = at = step.number;
        if (!first)
            first = n;
        if ((n % 512 == 0 || step.checkpoint) && !going(.3 + .65 * n / count))
            return !(cancelled = true);
        total += step.ms;
        const auto num = QString("%1").arg(n, 6, 10, QChar('0'));
        if (n == first || (step.checkpoint && n != last)) {
            QByteArray bytes;
            if (!projectText(replay, &bytes))
                return false;
            if (!put(n == first ? "start.wpro" : "full/" + num + ".wpro", bytes))
                return false;
        }
        if (!step.pen.isEmpty() || step.checkpoint) {
            // In a fast scripted batch only some strokes have a picture.
            const auto image = store.snapshot(n);
            if (image.isEmpty()) {
                if (step.checkpoint || store.hasSnapshot(n))
                    report.leftOut.append(said("step %1: its picture is missing or damaged").arg(n));
            } else if (!put((step.checkpoint ? "full/" : "snaps/") + num
                               + (image.startsWith("RIFF") ? ".webp" : ".png"),
                           image)) {
                return false;
            }
        }
        const QString text = scrub.action(step.action).replace('\n', ' ').replace('\r', ' ');
        if (text.startsWith("note ")
            && !notes.add(QByteArray::number(n) + " " + text.mid(5).toUtf8() + "\n"))
            return cannotWrite("notes.wpl", notes.reason());
        if (!log.add(QByteArray::number(step.ms) + (step.ai ? " a " : " u ") + text.toUtf8() + "\n"))
            return cannotWrite("log.wpl", log.reason());
        QJsonObject label { { "step", n }, { "frame", step.frame + 1 }, { "phase", phase },
            { "undoIndex", step.undo }, { "offset", pen.size() }, { "bytes", step.pen.size() } };
        if (step.undo > finalUndo)
            label["kept"] = false;
        if (!labels.add((n == first ? QByteArray() : QByteArray(",")) + json(label)))
            return cannotWrite("labels.json", labels.reason());
        if (!pen.add(step.pen))
            return cannotWrite("pen.bin", pen.reason());
        return true;
    });
    if (cancelled || !report.error.isEmpty())
        return false;
    if (!read)
        return fail(said("Step %1: the recording could not be read further.").arg(at));
    {
        QByteArray bytes;
        if (!projectText(replay, &bytes) || !put("end.wpro", bytes))
            return false;
    }
    if (!labels.add("]") || !pen.close(checks) || !log.close(checks) || !notes.close(checks)
        || !labels.close(checks))
        return cannotWrite("labels.json", labels.reason());
    {
        const auto compressed = compressPen(contentsOf(pen.path()));
        if (!compressed.isEmpty()) {
            if (!put("pen.bin.zst", compressed))
                return false;
            checks.remove("pen.bin");
            QFile::remove(pen.path());
        }
    }
    meta["hours"] = total / 3600000.;
    if (!report.leftOut.isEmpty()
        && !put("skipped.txt", report.leftOut.join('\n').toUtf8() + "\n"))
        return false;
    if (!put("meta.json", json(meta)) || !put("manifest.jsonl", json(meta) + "\n")
        || !put("checksums.json", json(checks)))
        return false;
    if (!going(.97))
        return false;
    if (!validateDataset(tmp.path()))
        return fail(said("The written files did not pass the check. The disk may be failing."));
    if (!going(1.))
        return false;
    if (!QDir().rename(tmp.path(), folder))
        return fail(said("The finished folder could not be named %1. Another program may hold it open.")
                .arg(QDir::toNativeSeparators(folder)));
    tmp.setAutoRemove(false);
    return true;
}
}
