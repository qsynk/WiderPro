#include "app/PlaybackController.h"

#include "app/Preferences.h"
#include "app/sound/SoundPlayer.h"
#include "core/Document.h"
#include "core/Scene.h"
#include "core/FlipSequence.h"

#include <algorithm>
#include <cmath>

namespace wp {

PlaybackController::PlaybackController(Document *doc, QObject *parent)
    : QObject(parent)
    , m_doc(doc)
{
    m_sound = new SoundPlayer(this);
    m_returnToStart = Preferences::instance()->value("timeline/returnToStart", false).toBool();
    m_timer.setTimerType(Qt::PreciseTimer);
    connect(&m_timer, &QTimer::timeout, this, &PlaybackController::tick);
    m_lastFps = doc->scene().fps;
    connect(doc, &Document::sceneSettingsChanged, this, [this]() {
        const double fps = m_doc->scene().fps;
        if (fps == m_lastFps)
            return;
        m_lastFps = fps;
        if (!m_playing)
            return;
        // The frame number is elapsed * fps: changing fps mid-play would jump the playhead.
        // Re-base the clock so it continues from the current frame at the new rate.
        m_startFrame = std::clamp(m_doc->currentFrame(), first(), last());
        restartSound();
        m_timer.start(std::max(4, int(1000.0 / (fps * m_speed) / 2)));
    });
    connect(doc, &Document::documentReset, this, [this]() {
        m_playedFrom = 0;
        stop();
        m_sound->stop();
        emit settingsChanged();
    });
    connect(doc, &Document::marksChanged, this, &PlaybackController::settingsChanged);
    connect(doc, &Document::marksChanged, this, &PlaybackController::restartSound);
    connect(doc, &Document::soundChanged, this, &PlaybackController::restartSound);
}

void PlaybackController::restartSound()
{
    if (!m_playing)
        return;
    m_startFrame = std::clamp(m_doc->currentFrame(), first(), last());
    m_clock.start();
    m_sound->start(m_doc->scene(), { m_doc->scene().fps, m_speed, first(), last(), m_startFrame, m_loop });
}

int PlaybackController::first() const
{
    const int last = m_doc->scene().frameCount - 1;
    const int start = rangeStart();
    return start >= 0 ? std::clamp(start, 0, last) : 0;
}

int PlaybackController::last() const
{
    const int lastFrame = m_doc->scene().frameCount - 1;
    const int end = rangeEnd();
    return end >= 0 ? std::clamp(end, first(), lastFrame) : lastFrame;
}

void PlaybackController::setLoop(bool loop)
{
    m_loop = loop;
    restartSound();
    emit settingsChanged();
}

int PlaybackController::rangeStart() const
{
    return m_doc->scene().marks.playStart;
}

int PlaybackController::rangeEnd() const
{
    const Scene &s = m_doc->scene();
    return s.marks.followContent ? s.contentEnd() : s.marks.playEnd;
}

bool PlaybackController::rangeFollowsContent() const
{
    return m_doc->scene().marks.followContent;
}

void PlaybackController::setReturnToStart(bool on)
{
    m_returnToStart = on;
    Preferences::instance()->setValue("timeline/returnToStart", on);
    emit settingsChanged();
}

void PlaybackController::setRange(int start, int end)
{
    // A range that was chosen by hand stops following the drawings.
    m_doc->setPlayRange(start, end, false);
}

void PlaybackController::setRangeFollowsContent(bool on)
{
    // Switched off, the end stays where the drawings had put it.
    const int end = on ? -1 : rangeEnd();
    m_doc->setPlayRange(rangeStart(), end, on);
}

void PlaybackController::setSpeed(double speed)
{
    const double clamped = std::clamp(speed, 0.1, 4.0);
    if (m_playing && clamped != m_speed) {
        // Re-base the clock so the playhead continues from where it is now.
        m_startFrame = std::clamp(m_doc->currentFrame(), first(), last());
        m_speed = clamped;
        restartSound();
        m_timer.start(std::max(4, int(1000.0 / (m_doc->scene().fps * m_speed) / 2)));
    } else {
        m_speed = clamped;
    }
    emit settingsChanged();
}

void PlaybackController::setMarkFilter(MarkFilter filter)
{
    if (filter == m_markFilter)
        return;
    m_markFilter = filter;
    emit settingsChanged();
}

int PlaybackController::filteredFrame(int frame) const
{
    if (m_markFilter == MarkFilter::All)
        return frame;
    const Layer *l = m_doc->currentLayer();
    return l ? filteredPlaybackFrame(*l, frame, first(), m_markFilter) : frame;
}

void PlaybackController::play()
{
    if (m_playing)
        return;
    m_playedFrom = m_doc->currentFrame();
    int start = m_playedFrom;
    if (start >= last() || start < first())
        start = first();
    m_doc->setCurrentFrame(start);
    m_startFrame = start;
    m_lastFps = m_doc->scene().fps;
    m_playing = true;
    restartSound();
    m_timer.start(std::max(4, int(1000.0 / (m_doc->scene().fps * m_speed) / 2)));
    emit playingChanged(true);
}

void PlaybackController::stop()
{
    if (!m_playing)
        return;
    m_timer.stop();
    m_sound->stop();
    m_playing = false;
    emit layerFrameOverride(0, -1);
    if (m_returnToStart)
        m_doc->setCurrentFrame(m_playedFrom);
    emit playingChanged(false);
}

void PlaybackController::toggle()
{
    m_playing ? stop() : play();
}

void PlaybackController::tick()
{
    const double fps = m_doc->scene().fps * m_speed;
    const int elapsedFrames = int(std::floor(m_clock.elapsed() / 1000.0 * fps));
    const int a = first(), b = last();
    const int span = b - a + 1;
    const int audible = m_sound->frame();
    int frame = audible >= 0 ? audible : m_startFrame + elapsedFrames;
    if (frame > b) {
        if (!m_loop) {
            m_doc->setCurrentFrame(b);
            stop();
            return;
        }
        frame = a + (frame - a) % std::max(1, span);
    }
    // Only the current layer flips by the filter; the playhead (camera, other
    // layers, audio) follows the real frame.
    const Layer *cur = m_doc->currentLayer();
    const int shown = filteredFrame(frame);
    if (cur && shown != frame)
        emit layerFrameOverride(cur->uid, shown);
    else
        emit layerFrameOverride(0, -1);
    m_doc->setCurrentFrame(frame);
}

void PlaybackController::nextFrame()
{
    const int f = m_doc->currentFrame() + 1;
    m_doc->setCurrentFrame(f > m_doc->scene().frameCount - 1 ? 0 : f);
}

void PlaybackController::previousFrame()
{
    const int f = m_doc->currentFrame() - 1;
    m_doc->setCurrentFrame(f < 0 ? m_doc->scene().frameCount - 1 : f);
}

void PlaybackController::firstFrame()
{
    m_doc->setCurrentFrame(first());
}

void PlaybackController::lastFrame()
{
    m_doc->setCurrentFrame(last());
}

} // namespace wp
