# Sound in animation projects

## Editing

Choose **File → Import → Sound…** or drop a local WAV, FLAC, MP3, Ogg Vorbis,
AAC or M4A on the canvas. It starts at the playhead. Drop on the timeline
to choose the start frame with the pointer. Import creates a track and
extends the scene if necessary. Undo reverses both changes together.

* Drag the middle of a clip to move it. Drag the lower part of either edge
  to trim. The small handles along the top adjust linear fades.
* Movement and trims snap to picture frames. Nearby flags, camera keys and
  transform keys of the current layer also attract the pointer.
* Double-click the track name to change it. **M** mutes a track and **S**
  solos it. A muted solo track stays silent. Several tracks can be soloed.
* Right-click a clip to split it at the playhead, change its gain or add a
  volume key. The line between keys is linear. The first and last values
  extend to the ends of the recording. Keys stay with the source when trimmed.
  A split keeps the ramp position on each side, even inside overlapping fades.
* Use Copy and Paste with the timeline focused. Click the destination track
  and put the playhead where the copy should begin. Overlapping clips mix
  together. The uppermost clip gets the click. Delete removes a clip.
  Right-click a track to remove it or change its volume.

The timeline speaker, playback volume and scrub toggle affect monitoring
only. Track and clip settings also affect exports. Scrubbing plays up to
71 ms from each visited frame. The original files need not stay on disk
after a successful save.

**File → Export → Sound…** writes the whole scene as uncompressed stereo WAV.
Video export uses the selected picture range. FFmpeg reads a temporary
WAV and encodes AAC for MP4, PCM for
MOV and Opus for WebM. Qt 6.8 can write MP4 with AAC directly from mixed
buffers when both encoders are available. The image sequence fallback has
no sound.

## Mouth from Sound

Prepare drawings on an unlocked drawing layer. In **Animation → Mouth from
Sound**, choose a track and layer. Assign a drawing to each of Closed,
Small, Open, Wide, Round and Teeth. Move the preview frame slider to inspect
the proposed drawing. Apply Exposures changes the layer and fills empty
dialogue cells with the names of the active shapes in one undo step.
Existing dialogue is kept.

Analysis uses the selected track in isolation, including its gain, trims and
fades, even if muted. It covers the first through last clip within the scene.
Quiet gaps close the mouth. The estimate uses RMS level and zero crossings of
the mono sum for each picture frame. It can confuse noise, music, opposite
stereo phases and different voices. It cannot transcribe words or recognise
phonemes. There is no network request, model or training file.

## Engine and limits

* The Rust crate uses Symphonia 0.5.5. See [dependency notices](SOUND-NOTICES.md).
  Mono and stereo at 4–384 kHz are converted with linear interpolation to
  48 kHz signed 16-bit stereo. Mono is duplicated. AAC support depends on the
  codec profile and container. Encrypted audio is unsupported.
* Positions are stereo sample indices. Intervals exclude their upper bound.
  Each picture boundary is rounded from its absolute time. The mixer uses
  integer gain in thousandths, 128-bit accumulation and one saturation at
  output. Given the same decoded PCM it produces the same samples regardless
  of block size. Cross-platform decoder parity has not been measured.
* Sources are limited to 12 hours and less than 4 GiB each. The encoded file
  is resident in memory and is copied during decoding. Allow room for both
  copies. Decoded data occupies 192,000 bytes per second in a temporary file,
  about 659 MiB per hour. The waveform starts with one min, max and RMS bin
  per 128 samples and combines groups of four. It takes about 10.3 MiB per
  hour before allocation overhead. A screen column includes any intersecting
  bins, so peaks can extend a little past edit boundaries. Drawing reads no PCM.
* The existing project reader caps animation length at 100,000 frames
  (69 minutes 27 seconds at 24 fps). A longer source stays available, but
  only the scene range plays and exports. Standard RIFF WAV output, including
  the temporary mix for FFmpeg, is limited to about 6 hours 13 minutes.
* A scene with no sound omits the optional field. A container stores each
  original recording once by SHA-256 across timelines, in checked 16 MiB
  chunks. An unchanged chunk is copied from the save cache without encoding
  it again. Atomic file replacement still writes the compressed bytes into
  the replacement file. Legacy text JSON uses embedded base64. Missing or
  damaged sound prevents opening the project and reports an error.
* A short read is checked against declared lengths, packet boundaries or
  end markers where available. A stream cut exactly between packets without
  a declared duration can be indistinguishable from a shorter recording.
* Playback feeds QAudioSink on a worker. The picture samples its processed
  time, so slow painting skips pictures. Playback speed changes pitch.
  A missing device, unsupported 48 kHz stereo format, stalled sink or build
  without Multimedia falls back to silent playback. Driver latency can
  differ from the processed time. The optional Multimedia build follows
  the existing WIDERPRO_CAMERA option.

## Measurements and checks

Linux x86-64, two CPU quota, 8 GiB memory, Rust 1.101, GCC 14 and Qt 6.8.3.
The opt-in Rust test generates one hour of 8 kHz mono PCM in memory. A
concurrent desktop build was running. These are observations from one run.

| Operation | Result |
| --- | ---: |
| Decode, resample, write cache and build waveform | 2.09 s |
| Peak process resident memory including fixture generation | 114,612 KiB |
| Query 1,920 overview columns, mean of 100 passes, excluding paint | 26.9 µs |
| Mix 2,048 frames, one track, mean of 1,000 blocks | 19.8 µs |

Run from the Rust workspace with enough temporary disk space.

```sh
cargo test --locked -p wp-sound --test sound hour -- --ignored --nocapture
```

The normal Rust tests generate PCM, decode the short tones in
`rust/crates/wp-sound/tests/data`, cut each format short and compare mixer
samples. A stress test sums 1,000 clips at maximum gain, then cancels them
with 1,000 opposite samples before clipping. The fixture script uses
FFmpeg's sine source. The Qt tests in
`tst_sound` exercise editing, save cache reuse, sharing and undo, including
a byte comparison of a silent project before import and after undo. The
clock test checks each boundary and its preceding sample for ten minutes at
24, 25, 24000/1001 and 30000/1001 fps. MP4 tests decode the output with
FFmpeg and check for the expected leading silence and signal. They skip
when the required tools or encoders are unavailable.

A separate offscreen check used a 1,160 × 270 timeline panel in both themes
with two short generated clips. Repainting the timeline view in the light
theme averaged 8.08 ms over 100 calls during a build. This includes the
drawing rows and excludes the window compositor. A virtual PulseAudio sink
captured non-zero output while scrubbing and looping. This does not measure
the latency of physical devices.

Additional manual checks exported half a second through background MP4,
MOV and WebM. Decoding each file gave two channels at 48 kHz with the
expected initial silence and subsequent tone. The MP4 decoder returned
24,576 samples per channel including AAC padding. MOV and WebM returned
24,000 each.
