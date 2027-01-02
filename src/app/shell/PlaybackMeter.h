#pragma once

#include <QElapsedTimer>
#include <QLabel>
#include <QTimer>

namespace wp {

class Document;
class PlaybackController;

// While playing, how many frames a second are really shown, over a corner of
// the canvas: a slow computer drops frames to keep time, and this says so.
class PlaybackMeter : public QLabel {
    Q_OBJECT

public:
    PlaybackMeter(Document *doc, PlaybackController *playback, QWidget *parent);

    // "24 fps" when all are shown, else "18 of 24 fps".
    static QString reading(double shown, double wanted);

private:
    void measure();

    Document *m_doc;
    PlaybackController *m_playback;
    QTimer m_timer;
    QElapsedTimer m_since;
    int m_frames = 0;
};

} // namespace wp
