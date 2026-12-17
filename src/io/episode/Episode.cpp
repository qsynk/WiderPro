#include "io/episode/Episode.h"

#include "io/ProjectIO.h"
#include "render/Renderer.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>
#include <QSaveFile>

#include <algorithm>
#include <cmath>

namespace wp::io {

namespace {

constexpr int kMaxField = 4096; // Characters of one string field
constexpr qint64 kMaxEpisodeFileBytes = 16 * 1024 * 1024;

QString tr(const char *s)
{
    return QCoreApplication::translate("wp::io::Episode", s);
}

QString bounded(const QJsonValue &v)
{
    return v.toString().left(kMaxField);
}

QString csvField(const QString &s)
{
    if (!s.contains(QLatin1Char(',')) && !s.contains(QLatin1Char('"')) && !s.contains(QLatin1Char('\n')))
        return s;
    QString t = s;
    t.replace(QLatin1Char('"'), QStringLiteral("\"\""));
    return QLatin1Char('"') + t + QLatin1Char('"');
}

QImage letterbox(const QImage &src, const QSize &size, const QColor &bg)
{
    if (src.size() == size)
        return src;
    QImage out(size, QImage::Format_ARGB32_Premultiplied);
    out.fill(bg);
    const QImage scaled = src.scaled(size, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    QPainter p(&out);
    p.drawImage((size.width() - scaled.width()) / 2, (size.height() - scaled.height()) / 2, scaled);
    return out;
}

QString cutBaseName(const EpisodeCut &cut, int index)
{
    QString base = cut.cutNumber.trimmed();
    if (base.isEmpty())
        base = QStringLiteral("cut%1").arg(index + 1, 3, 10, QLatin1Char('0'));
    // Keep the file name portable.
    for (QChar &c : base)
        if (!c.isLetterOrNumber() && c != QLatin1Char('-') && c != QLatin1Char('_'))
            c = QLatin1Char('_');
    return QStringLiteral("c%1_%2").arg(index + 1, 3, 10, QLatin1Char('0')).arg(base);
}

} // namespace

int Episode::indexOfFile(const QString &file) const
{
    for (int i = 0; i < cuts.size(); ++i)
        if (cuts[i].file == file)
            return i;
    return -1;
}

QString Episode::nextCutNumber() const
{
    int maxN = 0;
    for (const EpisodeCut &c : cuts) {
        bool ok = false;
        const int n = c.cutNumber.toInt(&ok);
        if (ok)
            maxN = std::max(maxN, n);
    }
    return QStringLiteral("%1").arg(maxN + 1, 3, 10, QLatin1Char('0'));
}

QStringList episodeStatuses()
{
    return { tr("Layout"), tr("Genga"), tr("Douga"), tr("Shiage"), tr("Satsuei"), tr("Done"),
        tr("Retake") };
}

QString resolveCutPath(const QString &episodeDir, const QString &file)
{
    if (file.isEmpty())
        return {};
    if (QFileInfo(file).isAbsolute() || episodeDir.isEmpty())
        return QDir::cleanPath(file);
    return QDir::cleanPath(QDir(episodeDir).filePath(file));
}

QJsonObject episodeToJson(const Episode &ep, const QString &episodeDir)
{
    QJsonArray cuts;
    for (const EpisodeCut &c : ep.cuts) {
        QString file = c.file;
        if (!episodeDir.isEmpty() && QFileInfo(file).isAbsolute()) {
            const QString rel = QDir(episodeDir).relativeFilePath(file);
            if (!rel.startsWith(QLatin1String("..")))
                file = rel; // Only below the episode folder: stays valid when the folder moves
        }
        QJsonObject o;
        o["file"] = file;
        o["cut"] = c.cutNumber;
        if (!c.status.isEmpty())
            o["status"] = c.status;
        if (!c.notes.isEmpty())
            o["notes"] = c.notes;
        cuts.append(o);
    }
    QJsonObject root;
    root["format"] = QStringLiteral("wpep");
    root["version"] = kEpisodeFormatVersion;
    root["title"] = ep.title;
    root["cuts"] = cuts;
    return root;
}

bool episodeFromJson(const QJsonObject &obj, Episode *out, QString *error)
{
    if (obj.value("format").toString() != QLatin1String("wpep")) {
        if (error)
            *error = tr("This is not an episode file.");
        return false;
    }
    if (obj.value("version").toInt(1) > kEpisodeFormatVersion) {
        if (error)
            *error = tr("This episode file was made by a newer version.");
        return false;
    }
    const QJsonArray cuts = obj.value("cuts").toArray();
    if (cuts.size() > kMaxEpisodeCuts) {
        if (error)
            *error = tr("The episode lists too many cuts.");
        return false;
    }
    Episode ep;
    ep.title = bounded(obj.value("title"));
    for (const QJsonValue &v : cuts) {
        const QJsonObject o = v.toObject();
        EpisodeCut c;
        c.file = bounded(o.value("file"));
        if (c.file.isEmpty())
            continue;
        c.cutNumber = bounded(o.value("cut"));
        c.status = bounded(o.value("status"));
        c.notes = bounded(o.value("notes"));
        ep.cuts.push_back(c);
    }
    if (out)
        *out = std::move(ep);
    return true;
}

bool saveEpisode(const Episode &ep, const QString &path, QString *error)
{
    const QString dir = QFileInfo(path).absolutePath();
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly)) {
        if (error)
            *error = tr("Could not write %1").arg(QDir::toNativeSeparators(path));
        return false;
    }
    f.write(QJsonDocument(episodeToJson(ep, dir)).toJson(QJsonDocument::Indented));
    if (!f.commit()) {
        if (error)
            *error = tr("Could not write %1").arg(QDir::toNativeSeparators(path));
        return false;
    }
    return true;
}

bool loadEpisode(const QString &path, Episode *out, QString *error)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        if (error)
            *error = tr("Could not read %1").arg(QDir::toNativeSeparators(path));
        return false;
    }
    if (f.size() > kMaxEpisodeFileBytes) {
        if (error)
            *error = tr("The episode file is too large.");
        return false;
    }
    QJsonParseError pe;
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll(), &pe);
    if (pe.error != QJsonParseError::NoError || !doc.isObject()) {
        if (error)
            *error = tr("The episode file is damaged.");
        return false;
    }
    return episodeFromJson(doc.object(), out, error);
}

EpisodeCutInfo inspectCut(const QString &path, const QSize &thumbSize)
{
    EpisodeCutInfo info;
    QString err;
    const std::unique_ptr<Scene> scene = loadScene(path, &err);
    if (!scene) {
        info.error = err.isEmpty() ? tr("Could not open the cut.") : err;
        return info;
    }
    info.ok = true;
    info.name = scene->name;
    info.frames = scene->frameCount;
    info.fps = scene->fps;
    info.width = scene->width;
    info.height = scene->height;
    if (thumbSize.isValid() && !thumbSize.isEmpty()) {
        const double s = std::min(double(thumbSize.width()) / std::max(1, scene->width),
            double(thumbSize.height()) / std::max(1, scene->height));
        info.thumbnail = Renderer::renderFrame(*scene, 0, std::max(0.01, s), false);
    }
    return info;
}

QString formatDuration(int frames, double fps)
{
    const int rate = std::max(1, int(std::lround(fps)));
    const int total = std::max(0, frames);
    const int secs = total / rate;
    return QStringLiteral("%1:%2+%3")
        .arg(secs / 60)
        .arg(secs % 60, 2, 10, QLatin1Char('0'))
        .arg(total % rate, 2, 10, QLatin1Char('0'));
}

namespace {

struct Totals {
    int frames = 0;
    double seconds = 0;
};

} // namespace

QString summaryCsv(const Episode &ep, const QVector<EpisodeCutInfo> &infos)
{
    QString out = QStringLiteral("Cut,File,Status,Frames,Seconds,Duration,Notes\n");
    Totals t;
    for (int i = 0; i < ep.cuts.size(); ++i) {
        const EpisodeCut &c = ep.cuts[i];
        const EpisodeCutInfo info = infos.value(i);
        QString frames, secs, dur;
        if (info.ok) {
            frames = QString::number(info.frames);
            secs = QString::number(info.seconds(), 'f', 2);
            dur = formatDuration(info.frames, info.fps);
            t.frames += info.frames;
            t.seconds += info.seconds();
        }
        out += QStringLiteral("%1,%2,%3,%4,%5,%6,%7\n")
                   .arg(csvField(c.cutNumber), csvField(QFileInfo(c.file).fileName()),
                       csvField(c.status), frames, secs, dur, csvField(c.notes));
    }
    const int rate = infos.isEmpty() || !infos.first().ok ? 24 : int(std::lround(infos.first().fps));
    out += QStringLiteral("Total,,,%1,%2,%3,\n")
               .arg(t.frames)
               .arg(t.seconds, 0, 'f', 2)
               .arg(formatDuration(int(std::lround(t.seconds * rate)), rate));
    return out;
}

QString summaryText(const Episode &ep, const QVector<EpisodeCutInfo> &infos)
{
    QString out;
    if (!ep.title.isEmpty())
        out += ep.title + QLatin1Char('\n');
    Totals t;
    for (int i = 0; i < ep.cuts.size(); ++i) {
        const EpisodeCut &c = ep.cuts[i];
        const EpisodeCutInfo info = infos.value(i);
        QString line = QStringLiteral("%1  %2").arg(c.cutNumber, -6).arg(QFileInfo(c.file).fileName(), -28);
        if (info.ok) {
            line += QStringLiteral("  %1 f  %2").arg(info.frames, 5).arg(formatDuration(info.frames, info.fps));
            t.frames += info.frames;
            t.seconds += info.seconds();
        } else {
            line += QStringLiteral("  ?");
        }
        if (!c.status.isEmpty())
            line += QStringLiteral("  [%1]").arg(c.status);
        out += line + QLatin1Char('\n');
    }
    out += QStringLiteral("Total: %1 cuts, %2 frames, %3 s\n")
               .arg(ep.cuts.size())
               .arg(t.frames)
               .arg(t.seconds, 0, 'f', 2);
    return out;
}

EpisodeRenderResult renderEpisode(const Episode &ep, const QString &episodeDir,
    const EpisodeRenderSettings &settings, const ProgressFn &progress)
{
    EpisodeRenderResult res;
    auto fail = [&res](const QString &msg) {
        res.ok = false;
        res.error = msg;
        return res;
    };
    if (ep.cuts.isEmpty())
        return fail(tr("The episode has no cuts."));
    if (settings.output.isEmpty())
        return fail(tr("Choose an output location first."));
    const bool video = exportFormatIsVideo(settings.format);
    if (settings.mode == EpisodeRenderSettings::Mode::OneVideo && !video)
        return fail(tr("Rendering the whole episode to one file needs a video format."));

    // Pass 1: frame counts and rates for exact progress. Skipped when the caller
    // already measured every cut (each cut is then loaded only once, below).
    QVector<int> frames;
    QVector<double> rates;
    int total = 0;
    bool haveKnown = settings.known.size() == ep.cuts.size();
    for (int i = 0; haveKnown && i < settings.known.size(); ++i)
        haveKnown = settings.known[i].ok && settings.known[i].frames > 0 && settings.known[i].fps > 0;
    for (int i = 0; i < ep.cuts.size(); ++i) {
        if (haveKnown) {
            frames.push_back(settings.known[i].frames);
            rates.push_back(settings.known[i].fps);
        } else {
            const QString path = resolveCutPath(episodeDir, ep.cuts[i].file);
            QString err;
            const std::unique_ptr<Scene> s = loadScene(path, &err);
            if (!s)
                return fail(tr("Cut %1: %2").arg(ep.cuts[i].cutNumber, err));
            frames.push_back(s->frameCount);
            rates.push_back(s->fps > 0 ? s->fps : 24.0);
        }
    }
    // One video: the first cut's rate is the video's rate; a cut with another
    // rate keeps its running time by repeating or skipping frames.
    auto outFrames = [&](int i) {
        if (settings.mode != EpisodeRenderSettings::Mode::OneVideo || i == 0)
            return frames[i];
        return std::max(1, int(std::lround(double(frames[i]) * rates[0] / rates[i])));
    };
    for (int i = 0; i < ep.cuts.size(); ++i)
        total += outFrames(i);

    int done = 0;
    auto report = [&]() {
        if (progress && !progress(done, total)) {
            res.cancelled = true;
            return false;
        }
        return true;
    };

    if (settings.mode == EpisodeRenderSettings::Mode::PerCut) {
        if (!QDir().mkpath(settings.output))
            return fail(tr("Could not create the output folder."));
        for (int i = 0; i < ep.cuts.size(); ++i) {
            QString err;
            const std::unique_ptr<Scene> s
                = loadScene(resolveCutPath(episodeDir, ep.cuts[i].file), &err);
            if (!s)
                return fail(tr("Cut %1: %2").arg(ep.cuts[i].cutNumber, err));
            ExportSettings es;
            es.format = settings.format;
            es.scale = settings.scale;
            es.from = 0;
            es.to = s->frameCount - 1;
            const QString base = QDir(settings.output).filePath(cutBaseName(ep.cuts[i], i));
            es.path = base + QLatin1Char('.') + exportFormatExtension(settings.format);
            const int before = done;
            bool cancelled = false;
            QString msg;
            const bool ok = exportScene(*s, es,
                [&](int d, int) {
                    done = before + d;
                    return report();
                },
                &msg, &cancelled);
            if (cancelled || res.cancelled) {
                res.cancelled = true;
                return res;
            }
            if (!ok)
                return fail(tr("Cut %1: %2").arg(ep.cuts[i].cutNumber, msg));
            done = before + s->frameCount;
            res.files << es.path;
            ++res.cutsDone;
            res.framesWritten += s->frameCount;
        }
        res.ok = true;
        return res;
    }

    // One video: a single ffmpeg pipe fed with every cut in order, every frame
    // fitted to the size of the first cut (letterboxed when a cut differs).
    const QString ffmpeg = findFfmpeg();
    if (ffmpeg.isEmpty())
        return fail(ffmpegMissingMessage());
    if (!QDir().mkpath(QFileInfo(settings.output).absolutePath()))
        return fail(tr("Could not create the output folder."));
    FfmpegPipe pipe;
    QSize size;
    QColor bg = Qt::black;
    for (int i = 0; i < ep.cuts.size(); ++i) {
        QString err;
        const std::unique_ptr<Scene> s = loadScene(resolveCutPath(episodeDir, ep.cuts[i].file), &err);
        if (!s) {
            pipe.abort();
            return fail(tr("Cut %1: %2").arg(ep.cuts[i].cutNumber, err));
        }
        if (i == 0) {
            size = exportSize(*s, settings.scale, true);
            bg = s->backgroundColor;
            if (!pipe.start(ffmpeg, ffmpegArguments(settings.format, size, s->fps, settings.output)))
                return fail(pipe.error());
        }
        const int count = s->frameCount > 0 ? outFrames(i) : 0;
        for (int k = 0; k < count; ++k) {
            const int f = std::min(s->frameCount - 1, int(double(k) * rates[i] / rates[0]));
            const QImage img = letterbox(Renderer::renderFrame(*s, f, settings.scale, false), size, bg);
            if (!pipe.writeFrame(img)) {
                const QString msg = pipe.error();
                pipe.abort();
                return fail(msg);
            }
            ++done;
            ++res.framesWritten;
            if (!report()) {
                pipe.abort();
                QFile::remove(settings.output);
                return res;
            }
        }
        ++res.cutsDone;
    }
    if (!pipe.finish())
        return fail(pipe.error());
    res.files << settings.output;
    res.ok = true;
    return res;
}

} // namespace wp::io
