#pragma once

#include "agent/replay/Player.h"

#include <QElapsedTimer>
#include <QTimer>
#include <QWidget>

class QLabel;

namespace wp::kit {
class Choice;
class IconButton;
class Toggle;
}

namespace wp::agent {
class ReplayPicture;
class ReplayBar;

// Watching a recording: its own window, which does not hold up drawing.
class ReplayWindow : public QWidget {
    Q_OBJECT
public:
    explicit ReplayWindow(const QString &database, QWidget *parent = nullptr);

    const QString &database() const { return m_database; }
    bool isPlaying() const { return m_timer.isActive(); }
    int stepCount() const { return int(m_steps.size()); }
    int shownStep() const { return m_shown; }
    int wantedStep() const { return m_step; }
    double speed() const;
    void togglePlay();
    // By hand: to the next or previous step in which something happens.
    void stepBy(int direction);
    void seek(int step);

protected:
    void keyPressEvent(QKeyEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;

private:
    void opened(const QVector<StepInfo> &steps);
    void showShot(const Shot &shot);
    void tick();
    void retime();
    void want(int step);
    void refresh();
    void updateStatus();
    void toggleFullScreen();

    QString m_database;
    Player *m_player;
    QVector<StepInfo> m_steps;
    Playtime m_time;
    QTimer m_timer;
    QElapsedTimer m_clock;
    double m_position = 0; // ms of playing time
    int m_step = 1, m_shown = 0;
    ReplayPicture *m_picture;
    ReplayBar *m_bar;
    QLabel *m_caption, *m_status;
    kit::IconButton *m_play, *m_full, *m_export;
    kit::Choice *m_speed;
    kit::Toggle *m_skip, *m_text, *m_pen;
    QWidget *m_controls;
};

} // namespace wp::agent
