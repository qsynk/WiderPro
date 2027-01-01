#pragma once
#include "agent/Journal.h"

#include <QElapsedTimer>
#include <QSqlDatabase>
#include <QTimer>

#include <functional>

namespace wp {
class Scene;
}
namespace wp::agent {
// A step without its contents.
struct StepInfo {
    qint64 ms = 0; // Since the step before
    int frame = 0;
    int penSamples = 0;
    bool checkpoint = false;
    bool changes = false; // The project is different after it
    bool ai = false;
};

// One database per local recording. Only the desktop opens a writable store.
class Store : public QObject {
public:
    Store(const QString &path, bool create);
    ~Store() override;
    bool good() const { return m_good; }
    QString error() const { return m_error; } // Why it is not
    // `picture` is the scene to draw for a stroke or checkpoint; null = none.
    bool append(const Step &step, const Scene *picture, const QString &phase);
    bool append(const Step &step, const Scene &scene, const QString &phase)
    {
        return append(step, &scene, phase);
    }
    QByteArray picture(const QByteArray &id) const; // A stored PNG by its hash
    bool flush();
    int count() const;
    int saved() const { return m_saved; } // Steps that a crash cannot take away any more
    int checkpoint(int number) const;
    Step read(int number, QString *phase = nullptr) const;
    // Every step from `first` on, in order, until `take` says no. Much faster
    // than reading them one by one. A step that cannot be unpacked has no
    // delta and `whole` false.
    bool forEach(int first,
        const std::function<bool(const Step &step, const QString &phase, bool whole)> &take) const;
    bool seek(Replay &replay, int number) const;
    bool hasSnapshot(int number) const;
    QByteArray snapshot(int number) const; // Empty when there is none or it is damaged
    QString created() const;
    qint64 drawingTime() const; // ms, each break cut to five seconds
    // All steps, by number - 1. A number missing in the recording is an empty
    // entry.
    QVector<StepInfo> index() const;
    // The stored picture of the last step up to `number` that has one.
    QByteArray lastPicture(int number) const;

private:
    bool fail();
    bool openFile(const QString &path);
    QString m_error;
    QSqlDatabase m_db;
    QTimer m_timer;
    bool m_good = false, m_writing = false, m_pending = false;
    int m_count = 0, m_saved = 0;
    QElapsedTimer m_since; // The first step that is not saved
};
}
