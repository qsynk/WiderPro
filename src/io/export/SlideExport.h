#pragma once

#include "core/Scene.h"

#include <QImage>
#include <QString>
#include <QStringList>
#include <QVector>

#include <atomic>
#include <functional>
#include <memory>

class QPainter;

namespace wp::io {

// Slides written out: a PDF with drawings as shapes where that is possible,
// pictures, or a video that stays on each slide for its time.

using Slides = QVector<std::shared_ptr<Scene>>; // From snapshotPages()

// True when something on the slide moves.
bool slideMoves(const Scene &scene);
// The frames a slide plays; 1 for a still one.
int slideFrames(const Scene &scene);

// The slide at `frame` with its paper, in the painter's units: the paper is
// (0, 0, width, height). `shapes` keeps drawings as shapes, for PDF.
void paintSlide(QPainter &p, const Scene &scene, int frame, bool shapes = false);
QImage slideImage(const Scene &scene, int frame, const QSize &into);

bool exportSlidesPdf(const Slides &slides, const QString &path, bool notes, QString *error);
// "dir/name.png" becomes "dir/name_001.png", ...
bool exportSlidePictures(const Slides &slides, const QString &path, QStringList *files, QString *error);

// The video's frames, one by one.
class SlideReel {
public:
    // `seconds` for the slides that say nothing themselves.
    SlideReel(Slides slides, double seconds, double fps);
    int frameCount() const { return m_total; }
    QSize size() const { return m_size; } // Even, as video wants it
    int slideAt(int frame) const;
    QImage frame(int index);

private:
    Slides m_slides;
    QVector<int> m_starts;
    int m_total = 0;
    double m_fps;
    QSize m_size;
    QImage m_kept; // Of a still slide
    int m_keptSlide = -1;
};

// Fails with a message when FFmpeg is not there.
bool exportSlidesVideo(const Slides &slides, const QString &path, double seconds, double fps,
    const std::atomic<bool> &cancel, const std::function<void(int, int)> &progress, QString *error);

} // namespace wp::io
