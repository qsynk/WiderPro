#pragma once

// Canvas-only and full-screen mode (G171): hides every dock, toolbar, menu bar,
// options bar, sliders, canvas bar and status bar so the canvas fills the screen,
// and restores the exact previous layout and window state on exit.

#include <QByteArray>
#include <QObject>
#include <QPointer>
#include <QVector>

class QMainWindow;
class QToolButton;
class QWidget;

namespace wp {

class CanvasView;

class CanvasOnlyController : public QObject {
    Q_OBJECT

public:
    static CanvasOnlyController *forWindow(QMainWindow *window, CanvasView *canvas = nullptr);

    bool isActive() const { return m_active; }
    bool isFullScreenMode() const { return m_active && m_fullScreen; }

    void setCanvasOnly(bool active, bool fullScreen = false);
    void toggleCanvasOnly();
    void toggleFullScreenCanvas();

    QToolButton *exitButton() const { return m_exitBtn; }

signals:
    void changed(bool active, bool fullScreen);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    explicit CanvasOnlyController(QMainWindow *window, CanvasView *canvas);
    void enter(bool fullScreen);
    void leave();
    void ensureExitButton();
    void positionExitButton();
    void styleExitButton();

    struct SavedWidget {
        QPointer<QWidget> widget;
        bool wasShown = false;
    };

    QPointer<QMainWindow> m_window;
    QPointer<CanvasView> m_canvas;
    QPointer<QToolButton> m_exitBtn;

    bool m_active = false;
    bool m_fullScreen = false;
    bool m_wasFullScreen = false;
    bool m_wasMaximized = false;
    QByteArray m_savedWindowState;
    QVector<SavedWidget> m_savedWidgets;
};

} // namespace wp
