#pragma once

#include <QPointer>
#include <QWidget>

class QHBoxLayout;

namespace wp {

class CanvasView;
class Document;
namespace kit {
    class IconButton;
}

// The usual next steps, under the selection area while there is one: deselect,
// invert, grow, shrink, fill, clear, copy to a new layer, move. It keeps out of
// the way while the pen is down. View > Selection Bar turns it off.
class SelectionBar : public QWidget {
    Q_OBJECT

public:
    // `parent` holds the canvas and what floats over it.
    SelectionBar(Document *doc, CanvasView *canvas, QWidget *parent);

    static bool isWanted();
    static void setWanted(bool on);

    // The steps, by name, also for tests: "deselect", "invert", "grow",
    // "shrink", "fill", "clear", "copy", "move".
    bool run(const QString &step);

protected:
    void paintEvent(QPaintEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void add(const QString &step, const QString &icon, const QString &tip);
    void refresh();
    bool moveSelected();

    Document *m_doc;
    CanvasView *m_canvas;
    QHBoxLayout *m_row;
    bool m_penDown = false;
};

} // namespace wp
