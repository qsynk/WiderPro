#pragma once

#include "core/Scene.h"

#include <QElapsedTimer>
#include <QFutureWatcher>
#include <QHash>
#include <QImage>
#include <QPointer>
#include <QPolygonF>
#include <QTimer>
#include <QVector>
#include <QWidget>

#include <memory>

namespace wp {

class PresenterView;

// The slides on the whole screen. Arrow keys, space, a click or a swipe go on;
// Escape ends. A slide with movement plays. The pointer and the pen only mark
// the screen: the project is never changed.
class PresentWindow : public QWidget {
    Q_OBJECT
public:
    enum class Mark { None, Pointer, Pen };

    // `slides` from io::snapshotPages().
    PresentWindow(QVector<std::shared_ptr<Scene>> slides, int start, QWidget *parent = nullptr);
    ~PresentWindow() override;

    // Full screen; notes and the next slide on a second screen if there is one.
    void start();

    int current() const { return m_current; }
    int count() const { return int(m_slides.size()); }
    void go(int index); // Kept within the slides
    void next() { go(m_current + 1); }
    void previous() { go(m_current - 1); }
    void setMark(Mark mark);
    Mark mark() const { return m_mark; }
    void clearDrawing(); // Of this slide
    const QVector<QPolygonF> &drawing() const;
    int playingFrame() const { return m_frame; }
    bool isPlaying() const { return m_play.isActive(); }
    // Where the slide lies in the window.
    QRectF slideRect() const;
    QImage picture(int index, const QSize &into) const; // The first frame
    QString notes(int index) const;

signals:
    void moved(int index);

protected:
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void closeEvent(QCloseEvent *event) override;
    bool event(QEvent *event) override;

private:
    // The buttons at the lower left, shown while the pointer moves.
    enum Button { Back, Forward, PointerButton, PenButton, Clear, End, ButtonCount };
    QRectF button(int index) const;
    const QImage &frameImage(int slide, int frame);
    void prepare(int slide); // The next one, ahead of time
    void show(bool controls);
    QPointF toSlide(const QPointF &at) const;

    QVector<std::shared_ptr<Scene>> m_slides;
    int m_current = 0;
    int m_frame = 0;
    QTimer m_play, m_hide;
    QElapsedTimer m_clock;
    // Pictures of frames at the window's size, by slide and frame.
    QHash<quint64, QImage> m_images;
    qsizetype m_bytes = 0;
    QFutureWatcher<QImage> m_ahead;
    int m_aheadSlide = -1;
    QSize m_aheadSize;
    Mark m_mark = Mark::None;
    QHash<int, QVector<QPolygonF>> m_strokes; // In slide units
    QPointF m_press, m_pointer;
    bool m_down = false, m_controls = false;
    QPointer<PresenterView> m_presenter;
};

// For the second screen: this slide, the next one, the notes and the time.
class PresenterView : public QWidget {
    Q_OBJECT
public:
    explicit PresenterView(PresentWindow *show);

protected:
    void paintEvent(QPaintEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;

private:
    QPointer<PresentWindow> m_show;
    QElapsedTimer m_since;
    QTimer m_tick;
};

} // namespace wp
