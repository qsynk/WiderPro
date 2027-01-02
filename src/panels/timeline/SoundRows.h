#pragma once

#include "core/SoundTrack.h"

#include <QObject>
#include <QPoint>

#include <optional>

class QPainter;
class QMouseEvent;
namespace wp {
class TimelineView;
class Document;
class SoundRows : public QObject {
    Q_OBJECT
public:
    SoundRows(TimelineView *view, Document *doc);
    int count() const;
    void paint(QPainter &p) const;

protected:
    bool eventFilter(QObject *, QEvent *event) override;

private:
    enum class Drag { None, Move, Left, Right, In, Out };
    int x(qint64 sample) const;
    qint64 time(int pixel) const;
    QRect row(int index) const;
    void menu(QPoint pos);
    void rename();
    enum class Level { Track, Clip, Key };
    void volume(Level level);
    void copy();
    void paste();
    void remove();
    void split();
    void move(int pixel);
    void press(QMouseEvent *e);
    TimelineView *m_view;
    Document *m_doc;
    int m_track = -1, m_clip = -1;
    Drag m_drag = Drag::None;
    int m_press = 0;
    SoundClip m_preview;
    std::optional<SoundClip> m_copy;
    QVector<int> m_snap;
};
}
