#pragma once

#include <QPointer>
#include <QTimer>
#include <QWidget>

class QLabel;

namespace wp {

class CanvasView;
class Document;

namespace kit {
    class Card;
    class IconButton;
    class PillRow;
}

// The pill in the corner of the canvas: art layer, onion skin, angle, zoom and
// the view options. It takes no room from the drawing.
class StatusPill : public QWidget {
    Q_OBJECT

public:
    StatusPill(Document *doc, CanvasView *canvas, QWidget *parent = nullptr);

    QString zoomText() const;
    QString angleText() const;
    void openViewOptions();
    void openArtLayers();

protected:
    void paintEvent(QPaintEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void refresh();
    void editZoom();

    Document *m_doc;
    CanvasView *m_canvas;
    QLabel *m_art, *m_angle, *m_zoom;
    kit::IconButton *m_onion, *m_options;
    QPointer<kit::Card> m_card;
    QPoint m_press;
    bool m_dragging = false;
    double m_dragStart = 0;
};

// Holds the canvas and what floats over it: the status pill and short messages.
class CanvasFrame : public QWidget {
    Q_OBJECT

public:
    CanvasFrame(Document *doc, CanvasView *canvas, QWidget *surface, QWidget *parent = nullptr);

    StatusPill *pill() const { return m_pill; }
    // A message at the top right that goes away by itself.
    void showMessage(const QString &text, int timeoutMs);
    QString message() const;

protected:
    void resizeEvent(QResizeEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void place();

    StatusPill *m_pill;
    QLabel *m_toast;
    QTimer m_toastTimer;
};

} // namespace wp
