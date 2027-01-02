#pragma once

#include "core/Pixels.h"

#include <QElapsedTimer>
#include <QFutureWatcher>
#include <QObject>
#include <QSet>
#include <QTimer>
#include <QVector>

#include <functional>

namespace wp {

class Document;
struct ProjectSession;

// Keeps the memory of painted drawings within a limit that follows the
// computer: pictures far from the frame shown, and not looked at lately, are
// packed in the background, and unpacked again ahead of where the playhead
// is going. Never while a stroke or another drag lasts.
class PixelKeeper : public QObject {
    Q_OBJECT
public:
    explicit PixelKeeper(Document *doc, QObject *parent = nullptr);
    ~PixelKeeper() override;

    // Unpacked pictures may take this much before far ones are packed.
    void setLimit(qint64 bytes) { m_limit = bytes; }
    qint64 limit() const { return m_limit; }
    static qint64 defaultLimit();

    // Projects waiting in other tabs: their pictures are all far ones. Asked
    // anew each time, so nothing of a closed project is remembered.
    void setOthers(std::function<QVector<ProjectSession *>()> others) { m_others = std::move(others); }

    // One round now and on this thread, busy or not (tests and measurements).
    void keepNow();
    // Memory of the unpacked pictures of all scenes and undo steps.
    qint64 unpackedBytes() const;

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    struct Job {
        QImage image;
        qint64 key = 0;
        PackedPtr packed;
    };
    // One picture and everything that holds it.
    struct Group {
        QVector<Pixels *> holders;
        qint64 bytes = 0;
        int distance = 0; // Frames from the playhead; large: not on any
        quint32 used = 0;
    };

    bool busy() const;
    Q_INVOKABLE void round();
    // Lets go what is cheap to let go, and says what else has to be packed.
    QVector<Job> trim();
    void install(const QVector<Job> &jobs);
    QHash<qint64, Group> gather() const;
    void forEachPixels(const std::function<void(Pixels &, int distance)> &visit) const;
    void frameShown(int frame);
    void prepareAhead();

    Document *m_doc;
    std::function<QVector<ProjectSession *>()> m_others;
    qint64 m_limit;
    QTimer m_timer;
    QFutureWatcher<void> m_packing, m_preparing;
    std::shared_ptr<QVector<Job>> m_jobs;
    // Being unpacked ahead: kept until the next round.
    QSet<const PackedPixels *> m_ahead;
    // Pictures that do not get smaller, by key().
    QSet<qint64> m_hopeless;
    QElapsedTimer m_lastInput;
    int m_frame = 0;
    int m_direction = 1;
    bool m_penDown = false;
    bool m_due = false; // A round is wanted as soon as nothing else is to do
};

} // namespace wp
