// MP4 with what Qt Multimedia and the system bring: no separate FFmpeg needed.
#pragma once

#include "io/export/VideoEncoding.h"
#include "core/SoundTrack.h"

#include <QSize>
#include <QString>

namespace wp::io {

bool qtVideoAvailable();
// `size` must have even sides. Runs on the calling thread, which may be a
// worker: pictures come from `image`, `sent` is told how many are in.
Encoding encodeWithQt(const QString &path, QSize size, double fps, int count, const NextFrame &image,
    const Sent &sent = {}, const Stop &stop = {}, const SoundTracks &sound = {}, int first = 0);
// The last way out where nothing can write video: frame_00001.png ... in a new
// folder. Returns the folder through `encoder`.
Encoding writePictures(const QString &folder, int count, const NextFrame &image, const Sent &sent = {},
    const Stop &stop = {});

} // namespace wp::io
