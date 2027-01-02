#pragma once

#include "core/SoundTrack.h"

// Sound that goes along when shots are split, joined and played one after the
// other. Places are in samples.
namespace wp {

// What sounds from `from` up to `to`, moved so that it begins at 0. Tracks that
// have nothing there stay, empty.
SoundTracks soundBetween(const SoundTracks &tracks, qint64 from, qint64 to);
// Puts `more` behind, beginning at `at`. Tracks of the same name and settings
// go on in one row; the clips of a sound that was cut there become one again.
void appendSound(SoundTracks &tracks, const SoundTracks &more, qint64 at);
// Only the tracks one hears, none of them marked as alone or silent: so that
// those of several shots can be mixed.
SoundTracks heardSound(const SoundTracks &tracks);

} // namespace wp
