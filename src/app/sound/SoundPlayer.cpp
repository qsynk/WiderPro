#include "app/sound/SoundPlayer.h"

#include "core/Scene.h"

#include <QTimer>

#include <algorithm>
#include <cmath>
#ifdef QT_MULTIMEDIA_LIB
#include <QAudioDevice>
#include <QAudioFormat>
#include <QAudioSink>
#include <QElapsedTimer>
#include <QIODevice>
#include <QMediaDevices>
#include <QVector>
#endif

namespace wp {
qint64 SoundClock::position(qint64 played) const
{
    const auto begin = soundSample(first, fps), end = soundSample(last + 1, fps);
    const auto at = soundSample(start, fps) + qint64(std::floor(played * speed));
    if (at < end || !loop || end <= begin)
        return at;
    return begin + (at - begin) % (end - begin);
}

int SoundClock::frame(qint64 played) const
{
    const auto sample = position(played);
    if (sample >= soundSample(last + 1, fps))
        return last + 1;
    int f = int(sample * fps / soundRate);
    // Rounding the boundary to the nearest sample can place it just before f+1.
    if (sample >= soundSample(f + 1, fps))
        ++f;
    return f;
}

class OutputWorker : public QObject {
public:
#ifdef QT_MULTIMEDIA_LIB
    std::unique_ptr<QAudioSink> sink;
    QIODevice *device = nullptr;
    QTimer *timer = new QTimer(this);
    SoundTracks tracks;
    SoundClock clock;
    std::shared_ptr<std::atomic_int> frame;
    qint64 written = 0, limit = 0, lastPlayed = 0;
    QElapsedTimer progress;
    QVector<int16_t> samples, output;

    OutputWorker()
    {
        timer->setTimerType(Qt::PreciseTimer);
        connect(timer, &QTimer::timeout, this, [this] { pump(); });
    }
    void stop()
    {
        timer->stop();
        if (sink)
            sink->reset();
        sink.reset();
        tracks.clear();
        if (frame)
            *frame = -1;
    }
    void volume(double v)
    {
        if (sink)
            sink->setVolume(float(v));
    }
    void start(const SoundTracks &input, SoundClock c, bool scrub,
        const std::shared_ptr<std::atomic_int> &current, double gain)
    {
        stop();
        frame = current;
        QAudioFormat format;
        format.setSampleRate(soundRate);
        format.setChannelCount(2);
        format.setSampleFormat(QAudioFormat::Int16);
        const auto audio = QMediaDevices::defaultAudioOutput();
        if (audio.isNull() || !audio.isFormatSupported(format)) {
            stop();
            return;
        }
        sink = std::make_unique<QAudioSink>(audio, format);
        sink->setBufferSize(4 * 2400);
        volume(gain);
        device = sink->start();
        if (!device) {
            stop();
            return;
        }
        tracks = input;
        clock = c;
        written = lastPlayed = 0;
        const auto span = soundSample(c.last + 1, c.fps) - soundSample(c.start, c.fps);
        limit = c.loop ? -1 : qint64(std::ceil(span / c.speed));
        if (scrub)
            limit = std::min<qint64>(limit, soundRate / 14);
        progress.start();
        timer->start(5);
        pump();
    }
    void pump()
    {
        if (sink->error() != QtAudio::NoError && sink->error() != QtAudio::UnderrunError) {
            stop();
            return;
        }
        const auto played
            = std::min(written, qRound64(sink->processedUSecs() * double(soundRate) / 1000000.));
        if (played != lastPlayed) {
            progress.restart();
            lastPlayed = played;
        }
        if (progress.elapsed() > 500) {
            stop();
            return;
        }
        *frame = clock.frame(played);
        if (limit >= 0 && played >= limit) {
            timer->stop();
            // Let the device drain its last period, especially for short scrubs.
            sink->stop();
            tracks.clear();
            return;
        }
        int room = int(std::min<qsizetype>(2400, sink->bytesFree() / 4));
        while (room > 0 && (limit < 0 || written < limit)) {
            const auto at = clock.position(written);
            const auto end = soundSample(clock.last + 1, clock.fps);
            int n = limit < 0 ? room : int(std::min<qint64>(limit - written, room));
            // A single read never straddles a loop point.
            const double phase = written * clock.speed - std::floor(written * clock.speed);
            n = int(std::min<double>(n, std::ceil((end - at - phase) / clock.speed)));
            // A non-binary speed can round a boundary in the opposite
            // direction to position(). Shorten the read before indexing it.
            while (n > 0 && clock.position(written + n - 1) < at)
                --n;
            if (n <= 0) {
                stop();
                return;
            }
            const int size = int(clock.position(written + n - 1) - at + 1);
            samples.resize(size * 2);
            if (!mixSound(tracks, at, size, samples.data())) {
                stop();
                return;
            }
            output.resize(n * 2);
            for (int i = 0; i < n; ++i) {
                const int pos = int(clock.position(written + i) - at);
                if (pos < 0 || pos >= size) {
                    stop();
                    return;
                }
                output[i * 2] = samples[pos * 2];
                output[i * 2 + 1] = samples[pos * 2 + 1];
            }
            const auto sent
                = device->write(reinterpret_cast<const char *>(output.constData()), n * 4);
            if (sent <= 0 || sent % 4 != 0)
                break;
            written += sent / 4;
            room -= int(sent / 4);
        }
    }
#else
    void stop() { }
    void volume(double) { }
#endif
};

SoundPlayer::SoundPlayer(QObject *parent)
    : QObject(parent)
{
}
SoundPlayer::~SoundPlayer()
{
    m_thread.quit();
    m_thread.wait();
}
void SoundPlayer::start(const Scene &scene, SoundClock clock, bool scrub)
{
    if (scene.sound.isEmpty() || scene.kind != ProjectKind::Animation) {
        stop();
        return;
    }
#ifdef QT_MULTIMEDIA_LIB
    if (!m_worker) {
        m_worker = new OutputWorker;
        m_worker->moveToThread(&m_thread);
        connect(&m_thread, &QThread::finished, m_worker, &QObject::deleteLater);
        m_thread.start();
    }
    if (m_frame)
        *m_frame = -2;
    m_frame = std::make_shared<std::atomic_int>(clock.start);
    QMetaObject::invokeMethod(
        m_worker,
        [worker = m_worker, tracks = scene.sound, clock, scrub, frame = m_frame,
            gain = m_mute ? 0. : m_volume] {
            if (frame->load() != -2)
                worker->start(tracks, clock, scrub, frame, gain);
        },
        Qt::QueuedConnection);
#endif
}
void SoundPlayer::stop()
{
    if (m_frame)
        *m_frame = -2;
    m_frame.reset();
    if (m_worker)
        QMetaObject::invokeMethod(m_worker, &OutputWorker::stop, Qt::QueuedConnection);
}
int SoundPlayer::frame() const
{
    return m_frame ? m_frame->load() : -1;
}
void SoundPlayer::setVolume(double value)
{
    m_volume = value;
    if (m_worker)
        QMetaObject::invokeMethod(
            m_worker, [w = m_worker, v = m_mute ? 0. : value] { w->volume(v); },
            Qt::QueuedConnection);
}
void SoundPlayer::setMuted(bool on)
{
    m_mute = on;
    setVolume(m_volume);
}
} // namespace wp
