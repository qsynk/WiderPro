// A recording as a video: the picture as it grew, in a chosen length.
#pragma once

#include "agent/Store.h"
#include "io/ProjectIO.h"

#include <QSize>

namespace wp::agent {

struct VideoOptions {
    enum class Size { FullHd, Project, Vertical };
    QString path; // The file: .mp4, or .mkv when lossless
    Size size = Size::FullHd;
    double fps = 30;
    double seconds = 60; // Of the drawing; 0: as long as it was drawn
    double hold = 2; // The finished picture stays at the end
    bool pen = true;
    bool lossless = false; // Needs FFmpeg
};
struct VideoResult {
    bool ok = false, cancelled = false;
    QString written; // The file, or the folder of pictures
    bool pictures = false; // No video could be written here
    QString error; // Why, or why only pictures
    int frames = 0;
};

// May run on a worker thread, with a Store opened on that thread.
VideoResult exportReplayVideo(const Store &store, const VideoOptions &options, const io::Progress &progress = {});

} // namespace wp::agent
