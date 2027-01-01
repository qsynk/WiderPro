#pragma once
#include <QObject>
#include <QThread>

#include <atomic>
#include <memory>

namespace wp {
class Scene;
class OutputWorker;

// One calculation for the sample feeder and the picture, including wraps.
struct SoundClock {
    double fps = 24, speed = 1;
    int first = 0, last = 0, start = 0;
    bool loop = false;
    qint64 position(qint64 played) const;
    int frame(qint64 played) const;
};

class SoundPlayer : public QObject {
public:
    explicit SoundPlayer(QObject *parent);
    ~SoundPlayer() override;
    void start(const Scene &scene, SoundClock clock, bool scrub = false);
    void stop();
    int frame() const;
    void setVolume(double value);
    void setMuted(bool on);
    bool scrubbing = true;

private:
    QThread m_thread;
    OutputWorker *m_worker = nullptr;
    std::shared_ptr<std::atomic_int> m_frame;
    bool m_mute = false;
    double m_volume = 1;
};
} // namespace wp
