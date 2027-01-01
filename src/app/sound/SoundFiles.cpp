#include "app/sound/SoundFiles.h"

#include "app/CommandRegistry.h"
#include "app/StatusTask.h"
#include "core/Document.h"

#include <QDataStream>
#include <QFileDialog>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QMainWindow>
#include <QPointer>
#include <QSaveFile>
#include <QtConcurrentRun>
#include <QtEndian>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <utility>

namespace wp {

bool isSoundFile(const QString &path)
{
    static const QStringList types { "wav", "flac", "mp3", "ogg", "oga", "aac", "m4a" };
    return types.contains(QFileInfo(path).suffix().toLower());
}

void importSound(Document *doc, QMainWindow *window, const QString &path, int frame)
{
    if (!doc || path.isEmpty() || doc->scene().kind != ProjectKind::Animation)
        return;
    auto cancelled = std::make_shared<std::atomic_bool>(false);
    auto task
        = new StatusTask(window, QObject::tr("Reading sound"), [cancelled] { *cancelled = true; });
    QObject::connect(doc, &Document::documentReset, task, [cancelled] { *cancelled = true; });
    struct Result {
        std::shared_ptr<const SoundSource> file;
        QString error;
    };
    auto job = new QFutureWatcher<Result>(task);
    QObject::connect(
        job, &QFutureWatcher<Result>::finished, task, [=, guard = QPointer<Document>(doc)] {
            auto r = job->result();
            if (!guard || *cancelled) {
                task->finish(QObject::tr("Sound import cancelled."));
                return;
            }
            if (!r.file) {
                task->finish(QObject::tr("Could not read sound. %1").arg(r.error));
                return;
            }
            const Scene &s = guard->scene();
            for (const auto &t : s.sound)
                for (const auto &c : t.clips)
                    if (c.source->id == r.file->id)
                        r.file = c.source;
            const auto start = soundSample(frame, s.fps);
            auto tracks = s.sound;
            const auto name = QFileInfo(path).completeBaseName();
            tracks.append(SoundTrack { name, { { r.file, start, 0, r.file->samples } } });
            const int end = int(std::ceil(double(start + r.file->samples) * s.fps / soundRate));
            guard->beginMacro(QObject::tr("Import Sound"));
            // The project reader accepts up to 100000 picture frames.
            if (s.frameCount < end && s.frameCount < 100000)
                guard->setSceneSettings(
                    s.width, s.height, s.fps, std::min(end, 100000), s.backgroundColor);
            guard->setSound(tracks, QObject::tr("Add Sound Track"));
            guard->endMacro();
            task->finish(end > s.frameCount
                    ? QObject::tr("The recording continues past the last frame.")
                    : QObject::tr("Imported %1").arg(name));
        });
    job->setFuture(QtConcurrent::run([path] {
        QFile file(path);
        Result result;
        if (!file.open(QIODevice::ReadOnly))
            result.error = file.errorString();
        else if (file.size() > UINT32_MAX)
            result.error = QObject::tr("The file is too large.");
        else {
            auto bytes = file.readAll();
            if (bytes.size() != file.size())
                result.error = file.errorString();
            else
                result.file = SoundSource::decode(std::move(bytes), &result.error);
        }
        return result;
    }));
}

QString writeSound(const QString &path, const SoundTracks &tracks, qint64 first, qint64 count,
    const std::function<bool()> &cancelled)
{
    if (first < 0 || count <= 0 || count > (UINT32_MAX - 36) / 4)
        return QObject::tr("This range does not fit in a WAV file.");
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return file.errorString();
    QDataStream out(&file);
    out.setByteOrder(QDataStream::LittleEndian);
    out.writeRawData("RIFF", 4);
    out << quint32(36 + count * 4);
    out.writeRawData("WAVEfmt ", 8);
    out << quint32(16) << quint16(1) << quint16(2) << quint32(soundRate) << quint32(soundRate * 4)
        << quint16(4) << quint16(16);
    out.writeRawData("data", 4);
    out << quint32(count * 4);
    QVector<int16_t> block(8192);
    while (count > 0) {
        if (cancelled && cancelled())
            return QObject::tr("Sound export cancelled.");
        const int n = int(std::min<qint64>(4096, count));
        if (!mixSound(tracks, first, n, block.data()))
            return QObject::tr("Could not mix the sound.");
        qToLittleEndian<qint16>(block.data(), n * 2, block.data());
        if (out.status() != QDataStream::Ok
            || file.write(reinterpret_cast<const char *>(block.constData()), n * 4) != n * 4)
            return file.errorString();
        first += n;
        count -= n;
    }
    return file.commit() ? QString() : file.errorString();
}

namespace {
    bool animation(const AppContext &ctx)
    {
        return ctx.doc && ctx.doc->scene().kind == ProjectKind::Animation;
    }
    void exportSound(const AppContext &ctx)
    {
        const auto path = QFileDialog::getSaveFileName(
            ctx.window, QObject::tr("Export Sound"), { }, QObject::tr("WAV files (*.wav)"));
        if (path.isEmpty())
            return;
        const auto &s = ctx.doc->scene();
        auto cancel = std::make_shared<std::atomic_bool>(false);
        auto task = new StatusTask(
            ctx.window, QObject::tr("Writing sound"), [cancel] { *cancel = true; });
        auto job = new QFutureWatcher<QString>(task);
        QObject::connect(job, &QFutureWatcher<QString>::finished, task, [job, task] {
            const auto error = job->result();
            task->finish(error.isEmpty() ? QObject::tr("Sound exported.") : error);
        });
        job->setFuture(QtConcurrent::run(
            [path, tracks = s.sound, n = soundSample(s.frameCount, s.fps), cancel] {
                return writeSound(path, tracks, 0, n, [cancel] { return cancel->load(); });
            }));
    }
}
WP_REGISTER_COMMAND(
    { "file.importSound", QT_TRANSLATE_NOOP("wp::Commands", "Sound..."), "File/Import", 335, { },
        [](const AppContext &ctx) {
            const auto path = QFileDialog::getOpenFileName(ctx.window, QObject::tr("Import Sound"),
                { }, QObject::tr("Sound files (*.wav *.flac *.mp3 *.ogg *.oga *.aac *.m4a)"));
            importSound(ctx.doc, ctx.window, path, ctx.doc->currentFrame());
        },
        animation, { }, "actions/import" })
WP_REGISTER_COMMAND({ "file.exportSound", QT_TRANSLATE_NOOP("wp::Commands", "Sound..."),
    "File/Export", 535, { }, exportSound,
    [](const AppContext &ctx) { return animation(ctx) && !ctx.doc->scene().sound.isEmpty(); }, { },
    "actions/export" })
} // namespace wp
