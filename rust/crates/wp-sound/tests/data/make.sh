#!/bin/sh
# Run in this folder. A short single-frequency test signal, no recording.
set -eu
for ext in flac mp3 ogg aac m4a; do
    ffmpeg -loglevel error -y -f lavfi -i sine=frequency=520:sample_rate=44100:duration=0.15 -map_metadata -1 -fflags +bitexact "tone.$ext"
done
