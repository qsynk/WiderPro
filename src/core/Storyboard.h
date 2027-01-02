#pragma once

#include "core/Scene.h"

#include <QString>
#include <QStringList>
#include <QVector>

#include <memory>

namespace wp {

class Document;

// A storyboard is the animation seen shot by shot: each shot is a timeline
// (a page), in reading order. Its card has a picture, what happens, what is
// said and how long it takes.
namespace storyboard {

    // The shots in order.
    QStringList shots(const Document &doc);
    const Scene *shot(const Document &doc, const QString &name);

    enum class Text { Action, Dialogue, Notes };
    // Also of a shot that is not open; one undo step (typing merges).
    bool setText(Document &doc, const QString &name, Text which, const QString &text);
    // Seconds become frames at the shot's rate.
    bool setLength(Document &doc, const QString &name, int frames);

    // From `frame` of the open shot on, it becomes a shot of its own after it.
    bool split(Document &doc, int frame);
    // The next shot's frames go to the end of this one, its layers in a folder.
    bool join(Document &doc, int index, QString *error = nullptr);

    // The camera's frame at the first and the last frame, in the pixels of a
    // picture of the first frame at `scale`. False when the camera stays.
    bool cameraMove(const Scene &shot, double scale, QPolygonF *from, QPolygonF *to);

    // All shots one after the other.
    class Animatic {
    public:
        explicit Animatic(const Document &doc); // Copies: usable on other threads
        int frameCount() const { return m_total; }
        double fps() const { return m_fps; }
        int shotCount() const { return int(m_shots.size()); }
        const Scene &shot(int index) const { return *m_shots[index]; }
        int shotAt(int frame) const;
        int startOf(int index) const { return m_starts[index]; }
        // Fitted into `size` on black.
        QImage frame(int index, const QSize &size) const;
        // Empty but for the sound of all shots, as they follow each other.
        const Scene &sound() const { return m_sound; }

    private:
        QVector<std::shared_ptr<Scene>> m_shots;
        QVector<int> m_starts;
        Scene m_sound;
        int m_total = 0;
        double m_fps = 24;
    };

    enum class Layout {
        Grid, // Six shots to a page, text under each picture
        Rows, // Four to a page, text beside the picture
        Large, // One shot to a page
    };
    bool exportPdf(const Document &doc, const QString &path, Layout layout, QString *error = nullptr);

} // namespace storyboard

} // namespace wp
