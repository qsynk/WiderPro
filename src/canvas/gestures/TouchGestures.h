#pragma once

// Fingers on the canvas. One draws (or moves the page); two move, zoom and
// turn it, snapping upright and sideways; a tap with two undoes, with three
// redoes; three swiping down copy, up paste; one held still picks the colour
// under it. While the pen is near, touches are the hand resting and do nothing.
// A finger draws only once it has clearly started a line, so that no gesture
// leaves a dot behind.

#include <QElapsedTimer>
#include <QObject>
#include <QPointF>
#include <QTimer>
#include <QVector>

class QTouchEvent;

namespace wp {

class CanvasView;

struct TouchSettings {
    bool oneFingerDraws = true; // Else it moves the page
    bool navigate = true; // Two fingers move, zoom and turn
    bool tapUndo = true;
    bool tapRedo = true;
    bool holdPicks = true;
    bool swipeCopies = true;
    bool ignorePalm = true;
    bool sizePresses = false; // The contact area counts as pressure

    static TouchSettings load();
};

class TouchGestures : public QObject {
    Q_OBJECT

public:
    explicit TouchGestures(CanvasView *canvas);

    bool handle(QTouchEvent *event); // Always takes the event
    // The pen is over the canvas or on it: a finger's line in the making goes.
    void penSeen();

    static constexpr int kPenAwayMs = 500, kTapMs = 300, kHoldMs = 500;

private:
    enum class Mode {
        Idle,
        Waiting, // One finger down, not yet clearly doing anything
        Drawing,
        Moving, // One finger moves the page
        Two,
        Three,
        Done, // Nothing more until all fingers are up
    };

    void begin();
    void finish(bool cancelled);
    void startDrawing();
    void send(int type, const QPointF &at);
    void moveView(const QPointF &from, const QPointF &to, double zoomBy, double turnBy);
    void hold();
    void say(const QString &text) const;

    CanvasView *m_canvas;
    TouchSettings m_settings;
    Mode m_mode = Mode::Idle;
    QVector<QPointF> m_path; // Of the first finger, until it draws
    QVector<double> m_pressures;
    QPointF m_start, m_middle; // The first finger's place; between the fingers
    double m_span = 0, m_angle = 0;
    double m_turn = 0; // The view's rotation before snapping
    bool m_turning = false, m_travelled = false;
    int m_most = 0; // Fingers at once in this touch
    QElapsedTimer m_clock; // Since the first finger came down
    QElapsedTimer m_pen; // Since the pen was last seen
    QTimer m_holdTimer;
};

} // namespace wp
