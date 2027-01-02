#include "io/export/MovieSound.h"
#include "VideoEncoding.h"

#include "ExportWriters.h"

#include <QDir>
#include <QElapsedTimer>
#include <QMutex>
#include <QSaveFile>
#include <QSettings>
#include <QTemporaryDir>

#include <algorithm>
#include <cmath>

namespace wp::io {
namespace {
    QMutex guard;
    QString last;
    struct Encoder {
        QString name;
        QString node;
        bool hardware = false;
    };
    QStringList supported(const QString &ffmpeg, const Stop &stop)
    {
        QProcess p;
        p.start(ffmpeg, { "-hide_banner", "-encoders" });
        QElapsedTimer t;
        t.start();
        while (p.state() != QProcess::NotRunning && !p.waitForFinished(50)) {
            if (t.elapsed() > 5000 || (stop && stop())) {
                p.kill();
                p.waitForFinished(1000);
                return { };
            }
        }
        QStringList list;
        for (const auto &line : p.readAllStandardOutput().split('\n')) {
            auto words = line.simplified().split(' ');
            if (words.size() >= 2 && words[0].startsWith('V'))
                list << QString::fromLatin1(words[1]);
        }
        return list;
    }
    QList<Encoder> choices(const VideoChoice &c, const QStringList &list)
    {
        QList<Encoder> result;
        if (c.hardware) {
            for (const auto *suffix : { "nvenc", "amf", "qsv", "videotoolbox", "vaapi" }) {
                const auto name = c.codec + "_" + suffix;
                if (!list.contains(name))
                    continue;
                if (name.endsWith("_vaapi")) {
                    for (const auto &node :
                        QDir("/dev/dri").entryList({ "renderD*" }, QDir::System | QDir::Files))
                        result.append({ name, "/dev/dri/" + node, true });
                } else
                    result.append({ name, { }, true });
            }
        }
        if (c.codec == "av1") {
            if (list.contains("libsvtav1"))
                result.append({ "libsvtav1" });
            result.append({ "libaom-av1" });
        } else
            result.append({ c.codec == "hevc" ? "libx265" : "libx264" });
        return result;
    }
    QStringList arguments(const Encoder &e, QSize size, double fps, const QString &path)
    {
        auto args = ffmpegArguments(ExportFormat::VideoMp4, size, fps, path);
        if (e.name == "libx264")
            return args;
        args = args.mid(0, args.indexOf("-c:v"));
        if (!e.node.isEmpty()) {
            args.prepend(e.node);
            args.prepend("-vaapi_device");
            args << "-vf" << "format=nv12,hwupload";
        } else
            args << "-pix_fmt" << (e.hardware ? "nv12" : "yuv420p");
        args << "-c:v" << e.name;
        if (e.hardware) {
            const auto kbps
                = std::clamp(size.width() * double(size.height()) * fps * 0.00022, 1000., 200000.);
            args << "-b:v" << QString::number(qRound(kbps)) + "k";
            if (e.name.endsWith("_videotoolbox"))
                args << "-allow_sw" << "0";
        } else if (e.name == "libx265")
            args << "-preset" << "medium" << "-crf" << "20";
        else if (e.name == "libaom-av1")
            args << "-cpu-used" << "6" << "-crf" << "24" << "-b:v" << "0";
        else
            args << "-preset" << "7" << "-crf" << "24";
        args << "-movflags" << "+faststart" << path;
        return args;
    }
    bool probe(const Encoder &e, const QString &ffmpeg, const QString &path, QSize size, double fps,
        const Stop &stop)
    {
        FfmpegPipe pipe;
        QElapsedTimer timeout;
        timeout.start();
        pipe.setCancellation([&] { return timeout.elapsed() > 10000 || (stop && stop()); });
        if (!pipe.start(ffmpeg, arguments(e, size, fps, path)))
            return false;
        QImage blank(size, QImage::Format_RGBA8888);
        if (blank.isNull())
            return false;
        blank.fill(Qt::black);
        return pipe.writeFrame(blank) && pipe.finish() && QFileInfo(path).size() > 0;
    }
    bool publish(const QString &source, const QString &target, const Stop &stop)
    {
        QFile in(source);
        QSaveFile out(target);
        if (!in.open(QIODevice::ReadOnly) || in.size() <= 0 || !out.open(QIODevice::WriteOnly))
            return false;
        while (!in.atEnd()) {
            if (stop && stop())
                return false;
            auto bytes = in.read(1024 * 1024);
            if (bytes.isEmpty() || out.write(bytes) != bytes.size())
                return false;
        }
        return out.commit();
    }
}
VideoChoice VideoChoice::load()
{
    QSettings s(QSettings::IniFormat, QSettings::UserScope, "qsynk", "WiderPro");
    VideoChoice c;
    c.hardware = s.value("performance/encoding", false).toBool()
        && !qEnvironmentVariableIntValue("WIDERPRO_CPU_ONLY");
    auto key = s.value("performance/codec").toString();
    if (key == "hevc" || key == "av1")
        c.codec = key;
    return c;
}
QString lastEncoding()
{
    QMutexLocker lock(&guard);
    return last;
}
Encoding encodeMp4(const QString &ffmpeg, const QString &path, QSize size, double fps, int count,
    const VideoChoice &choice, const NextFrame &image, const Sent &sent, const Stop &stop,
    const QString &sound)
{
    Encoding out;
    auto stopped = [&] { return stop && stop(); };
    auto fail = [&](const QString &reason) {
        out.cancelled = stopped();
        if (!out.cancelled)
            out.error = reason;
        return out;
    };
    if (stopped() || count <= 0 || size.isEmpty() || qint64(size.width()) * size.height() > 64000000
        || !std::isfinite(fps) || fps <= 0
        || !QStringList { "h264", "hevc", "av1" }.contains(choice.codec))
        return fail(QObject::tr("Invalid video dimensions, codec or frame rate."));
    QTemporaryDir temp(QFileInfo(path).absolutePath() + "/.wp-encode-XXXXXX");
    if (!temp.isValid())
        return fail(temp.errorString());
    const auto output = temp.filePath("movie.mp4");
    const auto list
        = choice.hardware || choice.codec == "av1" ? supported(ffmpeg, stop) : QStringList { };
    QString error;
    for (const auto &e : choices(choice, list)) {
        if (stopped())
            return fail({ });
        if (e.hardware && !probe(e, ffmpeg, temp.filePath("probe.mp4"), size, fps, stop)) {
            out.rejected << e.name;
            continue;
        }
        if (stopped())
            return fail({ });
        FfmpegPipe pipe;
        pipe.setCancellation(stop);
        bool ok = pipe.start(ffmpeg, MovieSound::attach(arguments(e, size, fps, output), sound, "aac"));
        for (int i = 0; ok && i < count; ++i) {
            if (stopped())
                return fail({ });
            const QImage frame = image(i);
            if (frame.isNull() || frame.size() != size)
                return fail(QObject::tr("Invalid video frame %1.").arg(i + 1));
            if (stopped())
                return fail({ });
            ok = pipe.writeFrame(frame);
            if (ok && sent && !sent(i + 1)) {
                out.cancelled = true;
                return out;
            }
        }
        if (!ok || !pipe.finish()) {
            error = pipe.error();
            out.rejected << e.name;
            continue;
        }
        if (stopped() || !publish(output, path, stop))
            return fail(QObject::tr("Could not publish %1.").arg(path));
        out.ok = true;
        out.encoder = e.name;
        QMutexLocker lock(&guard);
        last = QObject::tr("Last MP4 encoder: %1").arg(e.name);
        if (!out.rejected.isEmpty())
            last += QObject::tr(" (failed: %1)").arg(out.rejected.join(", "));
        return out;
    }
    return fail(QObject::tr("FFmpeg could not encode with %1. %2")
            .arg(out.rejected.join(", "), error.right(1024)));
}
QString encoderDiagnostics(const QString &ffmpeg, const Stop &stop)
{
    if (ffmpeg.isEmpty())
        return ffmpegMissingMessage();
    QTemporaryDir dir;
    if (!dir.isValid())
        return dir.errorString();
    const auto list = supported(ffmpeg, stop);
    QStringList lines;
    for (const auto *codec : { "h264", "hevc", "av1" })
        for (const auto &e : choices({ codec, true }, list)) {
            if (stop && stop())
                return QObject::tr("Encoder check cancelled.");
            if (!list.contains(e.name))
                continue;
            const bool ok = probe(e, ffmpeg, dir.filePath("probe.mp4"), { 640, 360 }, 24, stop);
            lines << e.name + " " + e.node
                    + (ok ? QObject::tr(" initialized") : QObject::tr(" failed"));
        }
    return lines.isEmpty() ? QObject::tr("No compatible FFmpeg encoders found.") : lines.join('\n');
}
}
