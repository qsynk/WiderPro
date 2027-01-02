#include "core/SoundTrack.h"

#include "core/Commands.h"
#include "core/Document.h"
#include "widerpro_rs.h"

#include <QCryptographicHash>

#include <cmath>
#include <utility>
#include <vector>

namespace wp {

std::shared_ptr<const SoundSource> SoundSource::decode(QByteArray bytes, QString *error)
{
    WpError why { };
    const auto *data = reinterpret_cast<const uint8_t *>(bytes.constData());
    auto result = std::make_shared<SoundSource>();
    result->audio.reset(wp_sound_decode(data, bytes.size(), &why), wp_sound_free);
    if (!result->audio) {
        if (error)
            *error = QString::fromUtf8(why.text);
        return { };
    }
    result->samples = qint64(wp_sound_frames(result->audio.get()));
    result->id
        = QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex());
    result->bytes = std::move(bytes);
    return result;
}

qint64 soundSample(int frame, double fps)
{
    return fps > 0 && frame > 0 ? std::llround(double(frame) * soundRate / fps) : 0;
}

bool mixSound(const SoundTracks &tracks, qint64 first, int count, int16_t *stereo)
{
    std::vector<WpSoundTrack> input;
    std::vector<std::vector<WpSoundClip>> clips;
    std::vector<std::vector<WpSoundKey>> keys;
    for (const auto &track : tracks) {
        auto &row = clips.emplace_back();
        for (const auto &c : track.clips) {
            if (!c.source || c.start >= first + count || c.end() <= first)
                continue;
            auto &curve = keys.emplace_back();
            for (const auto &k : c.keys)
                curve.push_back({ uint64_t(k.at), uint32_t(k.gain) });
            row.push_back({ c.source->audio.get(), uint64_t(c.start), uint64_t(c.in),
                uint64_t(c.out), uint64_t(c.fadeIn), uint64_t(c.fadeOut), uint64_t(c.fadeInOffset),
                uint64_t(c.fadeOutOffset), curve.data(), int32_t(curve.size()), uint32_t(c.gain) });
        }
        input.push_back(
            { row.data(), int32_t(row.size()), uint32_t(track.gain), track.mute, track.solo });
    }
    return wp_sound_mix(input.data(), int32_t(input.size()), uint64_t(first), stereo, count) == 1;
}

void Document::setSound(const SoundTracks &tracks, const QString &text)
{
    if (tracks == m_scene->sound || m_scene->kind != ProjectKind::Animation)
        return;
    for (const auto &track : tracks)
        for (const auto &clip : track.clips)
            if (!clip.source || !clip.source->audio || clip.start < 0
                || clip.start > 1000000000000LL || clip.in < 0 || clip.out <= clip.in
                || clip.out > clip.source->samples)
                return;
    m_undo->push(new SnapshotCommand<SoundTracks>(
        text, m_scene->sound, tracks, [this](const SoundTracks &state) {
            m_scene->sound = state;
            bump();
            emit soundChanged();
        }));
}
} // namespace wp
