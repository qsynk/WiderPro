#pragma once

#include "core/Types.h"

#include <QHash>
#include <QObject>
#include <QPixmap>
#include <QPointer>
#include <QThreadPool>
#include <QTimer>
#include <QVector>

namespace wp {

class Document;
class Layer;

// Small pictures of drawings for the timeline. A picture that is not ready is
// drawn a little later, a few milliseconds at a time, so scrolling through a
// long scene never waits. An edited drawing keeps its old picture until then.
class CelThumbs : public QObject {
    Q_OBJECT

public:
    explicit CelThumbs(Document *doc, QObject *parent = nullptr);

    // Null until it is drawn; ready() tells when.
    QPixmap get(const Layer *layer, const QString &drawing, const QSize &size, int frame = -1);
    int drawn() const { return m_drawn; } // For tests

signals:
    void ready(wp::Uid layer);

private:
    struct Key {
        Uid layer = 0;
        QString drawing;
        int frame = -1;
        bool operator==(const Key &o) const = default;
        friend size_t qHash(const Key &k, size_t seed) { return qHashMulti(seed, k.layer, k.drawing, k.frame); }
    };
    struct Entry {
        QPixmap pixmap;
        QSize size;
        bool stale = true;
        quint64 ticket = 0;
    };
    void work();

    QPointer<Document> m_doc;
    QHash<Key, Entry> m_entries;
    QVector<Key> m_queue; // The last asked for comes first: it is on screen
    QTimer m_timer;
    int m_drawn = 0;
    quint64 m_ticket = 0;
    bool m_rendering = false;
    QThreadPool m_pool;
};

} // namespace wp
