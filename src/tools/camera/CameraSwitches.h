#pragma once

#include <QPointer>
#include <QString>
#include <QWidget>

class QMenu;

namespace wp {

class Document;
class TimelineView;

// Two or more cameras in a cut. Each operation is one undo step.
namespace cameras {
    // A further camera that starts where the picture is now, on from `frame`.
    int add(Document &doc, int frame);
    void switchTo(Document &doc, int frame, int camera);
    void removeSwitch(Document &doc, int frame);
    void remove(Document &doc, int camera); // Not camera A
} // namespace cameras

// The track above the layers that says which camera is on. Only there when the
// cut has more than one.
class CameraSwitchTrack : public QWidget {
    Q_OBJECT

public:
    CameraSwitchTrack(Document *doc, TimelineView *view, QWidget *parent = nullptr);

    QSize sizeHint() const override;
    int xOfFrame(int frame) const;
    int frameAt(int x) const;
    QMenu *menuFor(int frame, QWidget *parent);

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void sync();
    int switchNear(int x) const; // Frame of the switch under x, or -1

    QPointer<Document> m_doc;
    QPointer<TimelineView> m_view;
    int m_drag = -1;
    int m_gesture = 0;
};

} // namespace wp
