#pragma once

#include "core/Document.h"

#include <QTimer>

#include <functional>

namespace wp::io {
// Compressed in memory only. A copy is an immutable snapshot for the export worker.
class TimelapseFrames {
public:
    enum class Format { Apng, Gif };
    int count() const { return int(m_png.size()); }
    qint64 bytes() const { return m_bytes; }
    QSize size() const { return m_size; }
    QString write(const QString &path, Format format, int fps,
        const std::function<bool(int, int)> &progress = { }) const;

private:
    friend class Timelapse;
    QVector<QByteArray> m_png;
    qint64 m_bytes = 0;
    QSize m_size;
};

class Timelapse : public QObject {
    Q_OBJECT
public:
    explicit Timelapse(Document &doc);
    bool recording() const { return m_timer.isActive(); }
    const TimelapseFrames &frames() const { return m_frames; }
    QString error() const { return m_error; }
    static constexpr qint64 maxBytes = 128LL << 20;
    static constexpr int maxFrames = 1800;
    bool start(int intervalMs = 2000, qint64 byteLimit = maxBytes, int frameLimit = maxFrames);
    void pause();
    void discard();
signals:
    void changed();

private:
    void sample();
    void stop(const QString &message);
    Document &m_doc;
    QTimer m_timer;
    TimelapseFrames m_frames;
    QImage m_last;
    QString m_error;
    bool m_pending = false;
    qint64 m_limit = 0;
    int m_max = 0;
};
}
