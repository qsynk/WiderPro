// Reads a recording on a thread of its own and draws the step that is wanted.
// The window is never held up: a new wish replaces the one before.
#pragma once

#include "agent/replay/Steps.h"

#include <QImage>
#include <QObject>
#include <QSize>
#include <QThread>

#include <memory>

namespace wp::agent {

// One step as it is shown.
struct Shot {
    int step = 0;
    QImage picture; // Null when this step cannot be shown
    QPointF pen; // Where the pen was last, 0..1 across the picture
    bool hasPen = false;
    QString action;
    bool ai = false;
};

class Player : public QObject {
    Q_OBJECT
public:
    explicit Player(const QString &database, QObject *parent = nullptr);
    ~Player() override;
    void open(); // Begins to read. Connect to the signals before.
    // The picture of `step`, at most `size` pixels. Answered by shot().
    void show(int step, QSize size);

signals:
    // The picture stored last, at once, while the rest is being read.
    void preview(const QImage &picture);
    // Empty when the recording cannot be read.
    void opened(const QVector<wp::agent::StepInfo> &steps);
    void shot(const wp::agent::Shot &shot);

private:
    class Worker;
    QThread m_thread;
    Worker *m_worker = nullptr;
};

} // namespace wp::agent
Q_DECLARE_METATYPE(wp::agent::Shot)
Q_DECLARE_METATYPE(wp::agent::StepInfo)
