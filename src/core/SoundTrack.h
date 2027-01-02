#pragma once

#include <QByteArray>
#include <QString>
#include <QVector>

#include <cstdint>
#include <memory>

struct WpSound;

namespace wp {

struct SoundSource {
    QByteArray bytes;
    QString id;
    std::shared_ptr<const WpSound> audio;
    qint64 samples = 0;
    static std::shared_ptr<const SoundSource> decode(QByteArray bytes, QString *error);
};

// All offsets are 48 kHz stereo sample frames. The out point is exclusive.
// Gains are thousandths. Keys follow the original audio when trimmed.
struct SoundKey {
    qint64 at = 0;
    int gain = 1000;
    bool operator==(const SoundKey &) const = default;
};

struct SoundClip {
    std::shared_ptr<const SoundSource> source;
    qint64 start = 0, in = 0, out = 0;
    qint64 fadeIn = 0, fadeOut = 0;
    int gain = 1000;
    QVector<SoundKey> keys;
    // Samples of each ramp outside this clip after splitting within a fade.
    qint64 fadeInOffset = 0, fadeOutOffset = 0;
    qint64 end() const { return start + out - in; }
    bool operator==(const SoundClip &) const = default;
};

struct SoundTrack {
    QString name;
    QVector<SoundClip> clips;
    int gain = 1000;
    bool mute = false, solo = false;
    bool operator==(const SoundTrack &) const = default;
};

using SoundTracks = QVector<SoundTrack>;
constexpr int soundRate = 48000;
qint64 soundSample(int frame, double fps);
bool mixSound(const SoundTracks &tracks, qint64 first, int count, int16_t *stereo);

} // namespace wp
