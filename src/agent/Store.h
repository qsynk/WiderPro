#pragma once
#include "agent/Journal.h"

#include <QSqlDatabase>
#include <QTimer>

namespace wp {
class Scene;
}
namespace wp::agent {
// One database per local recording. Only the desktop opens a writable store.
class Store : public QObject {
public:
    Store(const QString &path, bool create);
    ~Store() override;
    bool good() const { return m_good; }
    // `picture` is the scene to draw for a stroke or checkpoint; null = none.
    bool append(const Step &step, const Scene *picture, const QString &phase);
    bool append(const Step &step, const Scene &scene, const QString &phase)
    {
        return append(step, &scene, phase);
    }
    QByteArray picture(const QByteArray &id) const; // A stored PNG by its hash
    bool flush();
    int count() const;
    int checkpoint(int number) const;
    Step read(int number, QString *phase = nullptr) const;
    bool seek(Replay &replay, int number) const;
    bool hasSnapshot(int number) const;
    QByteArray snapshot(int number) const; // Empty when there is none or it is damaged
    QString created() const;

private:
    bool fail();
    QSqlDatabase m_db;
    QTimer m_timer;
    bool m_good = false, m_writing = false, m_pending = false;
    int m_count = 0;
};
}
