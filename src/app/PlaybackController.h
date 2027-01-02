#pragma once

#include "core/Types.h"

#include <QElapsedTimer>
#include <QObject>
#include <QTimer>

namespace wp {

class Document;
class SoundPlayer;

// Plays the scene at its frame rate by advancing the document's current frame.
// Frames are dropped (not slowed down) when drawing can't keep up.
class PlaybackController : public QObject {
    Q_OBJECT

public:
    explicit PlaybackController(Document *doc, QObject *parent = nullptr);

    SoundPlayer *sound() const { return m_sound; }
    bool isPlaying() const { return m_playing; }
    // The frames it goes through, inclusive.
    int firstPlayed() const { return first(); }
    int lastPlayed() const { return last(); }
    bool loop() const { return m_loop; }
    void setLoop(bool loop);
    // Optional play range (inclusive), kept in the scene. -1 = whole scene.
    int rangeStart() const;
    int rangeEnd() const;
    void setRange(int start, int end);
    // The range ends with the last drawing instead of at a fixed frame.
    bool rangeFollowsContent() const;
    void setRangeFollowsContent(bool on);
    // Flip only drawings with these marks while playing (G114): frames whose
    // drawing on the current layer does not pass hold the last one that does.
    MarkFilter markFilter() const { return m_markFilter; }
    void setMarkFilter(MarkFilter filter);
    // The frame shown for `frame` under the mark filter (frame itself for All).
    int filteredFrame(int frame) const;
    // Stopping goes back to the frame playing started on.
    bool returnToStart() const { return m_returnToStart; }
    void setReturnToStart(bool on);
    double speed() const { return m_speed; }
    void setSpeed(double speed); // 1.0 = scene fps

public slots:
    void play();
    void stop();
    void toggle();
    void nextFrame();
    void previousFrame();
    void firstFrame();
    void lastFrame();

signals:
    void playingChanged(bool playing);
    void settingsChanged();
    // The drawing layer `layer` shows its drawing of `frame` instead of the
    // playhead's while playing under a mark filter; (0, -1) clears it.
    void layerFrameOverride(Uid layer, int frame);

private:
    void tick();
    void restartSound();
    int first() const;
    int last() const;

    Document *m_doc;
    SoundPlayer *m_sound = nullptr;
    QTimer m_timer;
    QElapsedTimer m_clock;
    bool m_playing = false;
    bool m_loop = true;
    int m_startFrame = 0;
    int m_playedFrom = 0; // Where the playhead was when playing started
    bool m_returnToStart = false;
    double m_speed = 1.0;
    double m_lastFps = 0.0; // Scene fps the running clock was based on
    MarkFilter m_markFilter = MarkFilter::All;
};

} // namespace wp
