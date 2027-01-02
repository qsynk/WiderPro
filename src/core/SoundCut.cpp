#include "core/SoundCut.h"

#include <algorithm>

namespace wp {
namespace {

    void cutStart(SoundClip &c, qint64 by)
    {
        c.start += by;
        c.in += by;
        c.fadeInOffset += by;
        if (c.fadeInOffset >= c.fadeIn)
            c.fadeInOffset = c.fadeIn = 0;
    }

    void cutEnd(SoundClip &c, qint64 by)
    {
        c.out -= by;
        c.fadeOutOffset += by;
        if (c.fadeOutOffset >= c.fadeOut)
            c.fadeOutOffset = c.fadeOut = 0;
    }

    // `b` goes on exactly where `a` was cut.
    bool goesOn(const SoundClip &a, const SoundClip &b)
    {
        return a.source == b.source && a.end() == b.start && a.out == b.in && a.gain == b.gain
            && a.keys == b.keys && a.fadeOut == 0 && b.fadeIn == 0;
    }

} // namespace

SoundTracks soundBetween(const SoundTracks &tracks, qint64 from, qint64 to)
{
    SoundTracks out = tracks;
    for (SoundTrack &track : out) {
        QVector<SoundClip> kept;
        for (SoundClip c : std::as_const(track.clips)) {
            if (c.end() <= from || c.start >= to)
                continue;
            if (c.start < from)
                cutStart(c, from - c.start);
            if (c.end() > to)
                cutEnd(c, c.end() - to);
            c.start -= from;
            kept << c;
        }
        track.clips = kept;
    }
    return out;
}

void appendSound(SoundTracks &tracks, const SoundTracks &more, qint64 at)
{
    QVector<bool> taken(tracks.size(), false);
    for (const SoundTrack &track : more) {
        int row = -1;
        for (int i = 0; i < taken.size() && row < 0; ++i)
            if (!taken[i] && tracks[i].name == track.name && tracks[i].gain == track.gain
                && tracks[i].mute == track.mute && tracks[i].solo == track.solo)
                row = i;
        if (row >= 0) {
            taken[row] = true;
        } else {
            SoundTrack fresh = track;
            fresh.clips.clear();
            tracks << fresh;
            row = int(tracks.size()) - 1;
        }
        QVector<SoundClip> &clips = tracks[row].clips;
        for (SoundClip c : track.clips) {
            c.start += at;
            const auto before = std::find_if(clips.begin(), clips.end(),
                [&](const SoundClip &a) { return c.start == at && goesOn(a, c); });
            if (before == clips.end()) {
                clips << c;
                continue;
            }
            before->out = c.out;
            before->fadeOut = c.fadeOut;
            before->fadeOutOffset = c.fadeOutOffset;
        }
    }
}

SoundTracks heardSound(const SoundTracks &tracks)
{
    const bool alone
        = std::any_of(tracks.begin(), tracks.end(), [](const SoundTrack &t) { return t.solo; });
    SoundTracks out;
    for (SoundTrack t : tracks) {
        if (t.mute || (alone && !t.solo))
            continue;
        t.solo = false;
        out << t;
    }
    return out;
}

} // namespace wp
