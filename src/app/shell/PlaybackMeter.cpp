#include "app/shell/PlaybackMeter.h"

#include "app/PlaybackController.h"
#include "core/Document.h"

#include <cmath>

namespace wp {

PlaybackMeter::PlaybackMeter(Document *doc, PlaybackController *playback, QWidget *parent)
    : QLabel(parent)
    , m_doc(doc)
    , m_playback(playback)
{
    setObjectName(QStringLiteral("toast"));
    setAttribute(Qt::WA_TransparentForMouseEvents);
    move(10, 10);
    hide();
    m_timer.setInterval(1000);
    connect(&m_timer, &QTimer::timeout, this, &PlaybackMeter::measure);
    connect(doc, &Document::currentFrameChanged, this, [this] { ++m_frames; });
    connect(playback, &PlaybackController::playingChanged, this, [this](bool playing) {
        if (playing) {
            m_frames = 0;
            m_since.start();
            m_timer.start();
        } else {
            m_timer.stop();
            hide();
        }
    });
}

QString PlaybackMeter::reading(double shown, double wanted)
{
    const int w = int(std::lround(wanted));
    const int s = int(std::lround(shown));
    // A frame more or less is the measuring, not a drop.
    return s >= w - 1 ? tr("%1 fps").arg(w) : tr("%1 of %2 fps").arg(s).arg(w);
}

void PlaybackMeter::measure()
{
    const qint64 ms = m_since.restart();
    const int shown = m_frames;
    m_frames = 0;
    // A range of one frame never changes it.
    if (ms <= 0 || m_playback->lastPlayed() <= m_playback->firstPlayed())
        return;
    setText(reading(shown * 1000.0 / ms, m_doc->scene().fps * m_playback->speed()));
    adjustSize();
    show();
    raise();
}

} // namespace wp
