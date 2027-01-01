#pragma once

#include "core/Scene.h"
#include "panels/PanelRegistry.h"

#include <QPointer>
#include <QWidget>

class QCheckBox;
class QLabel;
class QPushButton;

namespace wp {

class SliderSpin;

// The camera's settings: looking through it, and what it follows. Shown in the
// card of the camera tool and in the Camera panel.
class CameraOptions : public QWidget {
    Q_OBJECT

public:
    explicit CameraOptions(const AppContext &ctx, QWidget *parent = nullptr);

    void followLayer(); // The current layer, group or peg
    void followSelection(); // What lies in the selected area, by tracking it
    void track(); // From the current frame on
    void stayInside(bool on); // Keeps the frame on the background
    void bake();
    void fitBackground(bool on);
    void stopFollowing();
    // A ready-made move from the current frame on; its keys can be changed.
    void addMove(CameraMove move, int frames, CameraEase ease);

private:
    int camera() const; // The one that is on at the current frame
    void change(const QString &text, const std::function<void(CameraFollow &)> &fn,
        const QString &key = {});
    void say(const QString &message);
    void sync();

    AppContext m_ctx;
    QPointer<Document> m_doc;
    QLabel *m_status = nullptr, *m_cameras = nullptr;
    int m_move = 0, m_length = 48, m_ease = 0; // Chosen in the card
    QPushButton *m_pick = nullptr, *m_track = nullptr, *m_bake = nullptr, *m_stop = nullptr,
                *m_next = nullptr;
    QCheckBox *m_on = nullptr, *m_horizontal = nullptr, *m_vertical = nullptr, *m_inside = nullptr,
              *m_autoKey = nullptr, *m_fit = nullptr;
    SliderSpin *m_closeness = nullptr, *m_deadZone = nullptr, *m_lookAhead = nullptr,
               *m_from = nullptr, *m_to = nullptr, *m_blendIn = nullptr, *m_blendOut = nullptr,
               *m_boxW = nullptr, *m_boxH = nullptr;
};

} // namespace wp
