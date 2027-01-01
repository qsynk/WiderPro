#include "io/export/QtVideo.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QTimer>
#include <QUrl>

#if defined(QT_MULTIMEDIA_LIB) && QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
#include <QAudioBufferInput>
#include <QAudioBuffer>
#include <QAudioFormat>
#include <QMediaCaptureSession>
#include <algorithm>
#include <QMediaFormat>
#include <QMediaRecorder>
#include <QVideoFrame>
#include <QVideoFrameInput>
#define WP_QT_VIDEO 1
#endif

namespace wp::io {
namespace {
    QString said(const char *text)
    {
        return QCoreApplication::translate("wp::Video", text);
    }
#ifdef WP_QT_VIDEO
    // H.264 plays everywhere; MPEG-4 is what is left where the system has no
    // H.264 encoder (some Linux systems).
    QMediaFormat::VideoCodec codec()
    {
        const auto codecs = QMediaFormat(QMediaFormat::MPEG4).supportedVideoCodecs(QMediaFormat::Encode);
        for (auto c : { QMediaFormat::VideoCodec::H264, QMediaFormat::VideoCodec::MPEG4 })
            if (codecs.contains(c))
                return c;
        return QMediaFormat::VideoCodec::Unspecified;
    }
#endif
}

bool qtVideoAvailable()
{
#ifdef WP_QT_VIDEO
    return !qEnvironmentVariableIsSet("WIDERPRO_NO_QT_VIDEO") && codec() != QMediaFormat::VideoCodec::Unspecified;
#else
    return false;
#endif
}

Encoding encodeWithQt(const QString &path, QSize size, double fps, int count, const NextFrame &image,
    const Sent &sent, const Stop &stop, const SoundTracks &sound, int first)
{
    Encoding out;
#ifdef WP_QT_VIDEO
    const auto fail = [&](const QString &why) {
        out.error = why;
        return out;
    };
    if (!qtVideoAvailable() || count <= 0 || size.isEmpty() || size.width() % 2 || size.height() % 2 || fps <= 0)
        return fail(said("No video encoder is available for this size."));
    QTemporaryDir dir(QFileInfo(path).absolutePath() + "/.wp-video-XXXXXX");
    if (!dir.isValid())
        return fail(dir.errorString());
    const QString part = dir.filePath("movie.mp4");

    QMediaCaptureSession session;
    QVideoFrameInput input;
    QAudioFormat pcm;
    pcm.setSampleRate(soundRate);
    pcm.setSampleFormat(QAudioFormat::Int16);
    pcm.setChannelCount(2);
    // Let the first buffer announce the format. With a preset format Qt 6.8
    // can start the video encoder without ever accepting the first buffer.
    QAudioBufferInput audio;
    QMediaRecorder recorder;
    session.setVideoFrameInput(&input);
    QMediaFormat format(QMediaFormat::MPEG4);
    format.setVideoCodec(codec());
    if (!sound.isEmpty()) {
        if (!format.supportedAudioCodecs(QMediaFormat::Encode).contains(QMediaFormat::AudioCodec::AAC))
            return fail(said("No AAC encoder is available."));
        session.setAudioBufferInput(&audio);
        format.setAudioCodec(QMediaFormat::AudioCodec::AAC);
        recorder.setAudioSampleRate(soundRate);
        recorder.setAudioChannelCount(2);
    }
    session.setRecorder(&recorder);
    recorder.setMediaFormat(format);
    recorder.setOutputLocation(QUrl::fromLocalFile(part));
    recorder.setVideoResolution(size);
    recorder.setVideoFrameRate(fps);
    recorder.setQuality(QMediaRecorder::VeryHighQuality);
    recorder.setEncodingMode(QMediaRecorder::ConstantQualityEncoding);

    QString error;
    QObject::connect(&recorder, &QMediaRecorder::errorOccurred, &recorder,
        [&error](QMediaRecorder::Error, const QString &text) { error = text; });
    // Waits in an event loop of its own until `done`, an error or a minute.
    const auto until = [&](const std::function<bool()> &done) {
        QEventLoop loop;
        QTimer tick;
        QElapsedTimer waited;
        waited.start();
        QObject::connect(&input, &QVideoFrameInput::readyToSendVideoFrame, &loop, &QEventLoop::quit);
        QObject::connect(&audio, &QAudioBufferInput::readyToSendAudioBuffer, &loop, &QEventLoop::quit);
        QObject::connect(&tick, &QTimer::timeout, &loop, &QEventLoop::quit);
        tick.start(10);
        while (!done()) {
            if (!error.isEmpty() || waited.elapsed() > 60000 || (stop && stop()))
                return false;
            loop.exec(QEventLoop::ExcludeUserInputEvents);
        }
        return true;
    };
    recorder.record();
    const qint64 begin = soundSample(first, fps);
    qint64 cursor = begin;
    for (int i = 0; i < count; ++i) {
        const QImage picture = image(i);
        if (picture.isNull() || picture.size() != size) {
            recorder.stop();
            return fail(said("Frame %1 could not be drawn.").arg(i + 1));
        }
        QVideoFrame frame(picture.convertToFormat(QImage::Format_RGBX8888));
        frame.setStartTime(qRound64(i * 1000000.0 / fps));
        frame.setEndTime(qRound64((i + 1) * 1000000.0 / fps));
        frame.setStreamFrameRate(fps);
        bool sentNow = until([&] { return input.sendVideoFrame(frame); });
        const auto end = soundSample(first + i + 1, fps);
        while (sentNow && !sound.isEmpty() && cursor < end) {
            const int n = int(std::min<qint64>(1024, end - cursor));
            QAudioBuffer buffer(n, pcm, (cursor - begin) * 1000000 / soundRate);
            if (!buffer.isValid() || !mixSound(sound, cursor, n, buffer.data<int16_t>())) {
                recorder.stop();
                return fail(said("Could not mix the sound."));
            }
            sentNow = until([&] { return audio.sendAudioBuffer(buffer); });
            cursor += n;
        }
        if (!sentNow || (sent && !sent(i + 1))) {
            out.cancelled = sentNow || (stop && stop());
            recorder.stop();
            return out.cancelled ? out
                                 : fail(said("The video encoder stopped at frame %1. %2").arg(i + 1).arg(error));
        }
    }
    // An empty frame ends the stream.
    if (!sound.isEmpty() && !until([&] { return audio.sendAudioBuffer(QAudioBuffer()); })) {
        recorder.stop();
        return fail(said("Could not finish the sound track."));
    }
    until([&] { return input.sendVideoFrame(QVideoFrame()); });
    recorder.stop();
    until([&] { return recorder.recorderState() == QMediaRecorder::StoppedState; });
    if (stop && stop()) {
        out.cancelled = true;
        return out;
    }
    if (!error.isEmpty() || QFileInfo(part).size() <= 0)
        return fail(said("The video encoder failed. %1").arg(error));
    QFile::remove(path);
    if (!QFile::rename(part, path))
        return fail(said("Could not write %1").arg(QDir::toNativeSeparators(path)));
    out.ok = true;
    out.encoder = codec() == QMediaFormat::VideoCodec::H264 ? "Qt H.264" : "Qt MPEG-4";
#else
    Q_UNUSED(path) Q_UNUSED(size) Q_UNUSED(fps) Q_UNUSED(count) Q_UNUSED(image) Q_UNUSED(sent) Q_UNUSED(stop)
    out.error = said("This build has no video encoder of its own.");
#endif
    return out;
}

Encoding writePictures(const QString &folder, int count, const NextFrame &image, const Sent &sent, const Stop &stop)
{
    Encoding out;
    QString name = folder;
    for (int n = 2; QFileInfo::exists(name); ++n)
        name = folder + " " + QString::number(n);
    if (!QDir().mkpath(name)) {
        out.error = said("Could not make the folder %1").arg(QDir::toNativeSeparators(name));
        return out;
    }
    const QDir dir(name);
    for (int i = 0; i < count; ++i) {
        const QImage picture = image(i);
        const QString file = dir.filePath(QStringLiteral("frame_%1.png").arg(i + 1, 5, 10, QLatin1Char('0')));
        const bool written = !picture.isNull() && picture.save(file, "PNG");
        out.cancelled = (stop && stop()) || (written && sent && !sent(i + 1));
        if (out.cancelled || !written) {
            if (!written)
                out.error = said("Could not write %1").arg(QDir::toNativeSeparators(file));
            QDir(name).removeRecursively();
            return out;
        }
    }
    out.ok = true;
    out.encoder = name;
    return out;
}

} // namespace wp::io
