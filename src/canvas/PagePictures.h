#pragma once

#include <QFutureWatcher>
#include <QHash>
#include <QImage>
#include <QObject>
#include <QRectF>
#include <QSet>

#include <functional>
#include <memory>

class QPainter;

namespace wp {

class Document;
class Scene;

// Pictures of the pages that lie around the edited one on an endless strip.
// They are made on other threads, as sharp as the view needs, and kept within
// a limit, so that a strip of any length scrolls smoothly and needs little.
class PagePictures : public QObject {
    Q_OBJECT
public:
    explicit PagePictures(Document *doc, QObject *parent = nullptr);
    ~PagePictures() override;

    // True when the pages of the project lie below each other on the canvas.
    bool isStrip() const;
    // Paints the pages that are seen in `view` (stage of the edited page) and
    // asks for pictures that are missing, old or too coarse. The edited page
    // itself only with `withCurrent`, for places the canvas has not drawn yet.
    // `afterPapers` paints what lies between the papers and the art.
    void paint(QPainter &p, const QRectF &view, double scale, bool withCurrent = false,
        const std::function<void()> &afterPapers = {});
    // What the canvas showed of a page when the editing moved on to another one:
    // stands in until its picture is there. `rect` is of the page's own stage.
    void standIn(const QString &name, const QImage &image, const QRectF &rect);
    // Waits for the pictures that were asked for (tests, exports of the view).
    void finish();
    qsizetype bytes() const { return m_bytes; }

signals:
    void changed(); // A picture is ready

private:
    struct Picture {
        QImage image;
        QRectF rect; // Of its own stage
        double scale = 0;
        quint64 used = 0;
        const void *who = nullptr; // The page's root: a name can be used again
        bool stale = false;
        QImage seen; // See standIn
        QRectF seenRect;
    };
    void want(const QString &name, const Scene &scene, double scale);
    void next();
    void trim();

    Document *m_doc;
    QHash<QString, Picture> m_pictures;
    quint64 m_clock = 0;
    qsizetype m_bytes = 0;

    struct Job {
        QString name;
        double scale = 0;
        std::shared_ptr<Scene> scene;
        const void *who = nullptr;
    };
    QList<Job> m_queue; // The newest wish first
    Job m_running;
    bool m_changedMeanwhile = false;
    QFutureWatcher<Picture> m_watcher;
};

} // namespace wp
