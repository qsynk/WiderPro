#pragma once

#include <QFutureWatcher>
#include <QHash>
#include <QImage>
#include <QList>
#include <QObject>
#include <QSet>
#include <QThreadPool>

namespace wp {

class Document;
class Layer;

// Small pictures of the pages, made one at a time on another thread and kept
// within a limit. Nothing is drawn on the interface thread.
class PageThumbnails : public QObject {
    Q_OBJECT
public:
    explicit PageThumbnails(Document *doc, QObject *parent = nullptr);
    ~PageThumbnails() override;

    // What is there of this page (perhaps old or empty); asks for a new one when
    // there is none, or the page or the size changed. `box` is in device pixels.
    QImage picture(const QString &page, const QSize &box);
    // The page was edited: its picture is out of date.
    void touch(const QString &page);
    void touchAll();
    void clear();
    // Waits for all that was asked for (tests).
    void finish();
    qsizetype bytes() const { return m_bytes; }
    void setLimit(qsizetype bytes) { m_limit = bytes; }
    int made() const { return m_made; }

signals:
    void ready(const QString &page);

private:
    struct Entry {
        QImage image;
        QSize box;
        const Layer *who = nullptr; // The page's root: a name can be used again
        bool stale = false;
        quint64 used = 0;
    };
    struct Wish {
        QString page;
        QSize box;
    };
    void next();
    void trim();

    Document *m_doc;
    QHash<QString, Entry> m_entries;
    QList<Wish> m_queue; // The newest first
    Wish m_running;
    const Layer *m_runningWho = nullptr;
    bool m_runningStale = false;
    QThreadPool m_pool;
    QFutureWatcher<QImage> m_watcher;
    qsizetype m_bytes = 0;
    qsizetype m_limit = 12 * 1024 * 1024;
    quint64 m_clock = 0;
    int m_made = 0;
};

} // namespace wp
