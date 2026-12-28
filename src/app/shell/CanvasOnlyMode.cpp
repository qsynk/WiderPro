#include "app/shell/CanvasOnlyMode.h"

#include "app/CommandRegistry.h"
#include "app/MainWindow.h"
#include "app/Theme.h"
#include "canvas/CanvasView.h"

#include <QEvent>
#include <QMainWindow>
#include <QToolButton>

namespace wp {

CanvasOnlyController *CanvasOnlyController::forWindow(QMainWindow *window, CanvasView *canvas)
{
    if (!window)
        return nullptr;
    if (auto *existing = window->findChild<CanvasOnlyController *>(
            QStringLiteral("wp_canvasOnlyController"), Qt::FindDirectChildrenOnly)) {
        if (canvas && !existing->m_canvas)
            existing->m_canvas = canvas;
        return existing;
    }
    if (!canvas) {
        if (auto *mw = qobject_cast<MainWindow *>(window))
            canvas = mw->canvas();
        else
            canvas = window->findChild<CanvasView *>();
    }
    auto *ctrl = new CanvasOnlyController(window, canvas);
    ctrl->setObjectName(QStringLiteral("wp_canvasOnlyController"));
    return ctrl;
}

CanvasOnlyController::CanvasOnlyController(QMainWindow *window, CanvasView *canvas)
    : QObject(window)
    , m_window(window)
    , m_canvas(canvas)
{
    if (m_canvas)
        m_canvas->installEventFilter(this);
    connect(ThemeNotifier::instance(), &ThemeNotifier::themeChanged, this,
        &CanvasOnlyController::styleExitButton);
}

void CanvasOnlyController::setCanvasOnly(bool active, bool fullScreen)
{
    if (!m_window)
        return;
    if (!active) {
        if (m_active)
            leave();
        return;
    }
    if (!m_active) {
        enter(fullScreen);
        return;
    }
    // Already in canvas-only mode: switch between windowed and full-screen cleanly.
    if (m_fullScreen == fullScreen)
        return;
    m_fullScreen = fullScreen;
    if (m_fullScreen) {
        if (!m_window->isFullScreen())
            m_window->showFullScreen();
    } else if (!m_wasFullScreen && m_window->isFullScreen()) {
        if (m_wasMaximized)
            m_window->showMaximized();
        else
            m_window->showNormal();
    }
    positionExitButton();
    emit changed(m_active, m_fullScreen);
}

void CanvasOnlyController::toggleCanvasOnly()
{
    if (m_active && !m_fullScreen)
        setCanvasOnly(false, false);
    else
        setCanvasOnly(true, false);
}

void CanvasOnlyController::toggleFullScreenCanvas()
{
    if (m_active && m_fullScreen)
        setCanvasOnly(false, false);
    else
        setCanvasOnly(true, true);
}

void CanvasOnlyController::enter(bool fullScreen)
{
    m_wasFullScreen = m_window->isFullScreen();
    m_wasMaximized = m_window->isMaximized();
    if (auto *mw = qobject_cast<MainWindow *>(m_window))
        mw->setChromeVisible(false);

    m_active = true;
    m_fullScreen = fullScreen;
    if (m_fullScreen && !m_window->isFullScreen())
        m_window->showFullScreen();

    ensureExitButton();
    if (m_exitBtn) {
        m_exitBtn->show();
        m_exitBtn->raise();
        positionExitButton();
    }
    if (m_canvas)
        m_canvas->setFocus();

    emit changed(m_active, m_fullScreen);
}

void CanvasOnlyController::leave()
{
    const bool restoreFullScreen = m_fullScreen;
    m_active = false;
    m_fullScreen = false;

    if (m_exitBtn)
        m_exitBtn->hide();

    if (restoreFullScreen && !m_wasFullScreen && m_window->isFullScreen()) {
        if (m_wasMaximized)
            m_window->showMaximized();
        else
            m_window->showNormal();
    }

    if (auto *mw = qobject_cast<MainWindow *>(m_window))
        mw->setChromeVisible(true);

    if (m_canvas)
        m_canvas->setFocus();
    if (auto *mw = qobject_cast<MainWindow *>(m_window))
        mw->updateAllMenuStates();

    emit changed(false, false);
}

void CanvasOnlyController::ensureExitButton()
{
    if (m_exitBtn || !m_canvas)
        return;
    auto *btn = new QToolButton(m_canvas);
    btn->setText(tr("Exit Canvas-Only"));
    btn->setToolTip(tr("Restore panels and toolbars (Shift+Tab or F11)"));
    btn->setCursor(Qt::PointingHandCursor);
    connect(btn, &QToolButton::clicked, this, [this]() { setCanvasOnly(false, false); });
    m_exitBtn = btn;
    styleExitButton();
}

void CanvasOnlyController::styleExitButton()
{
    if (!m_exitBtn)
        return;
    const ThemeColors &tc = Theme::colors();
    QColor bg = tc.panel;
    bg.setAlpha(215);
    m_exitBtn->setStyleSheet(QStringLiteral(
        "QToolButton{background:rgba(%1,%2,%3,%4);color:%5;border:1px solid %6;"
        "border-radius:12px;padding:4px 10px;font-size:11px;}"
        "QToolButton:hover{background:%7;color:%8;border-color:%7;}")
                                 .arg(bg.red())
                                 .arg(bg.green())
                                 .arg(bg.blue())
                                 .arg(bg.alpha())
                                 .arg(tc.text.name(), tc.border.name(), tc.accent.name(),
                                     tc.accentText.name()));
    m_exitBtn->adjustSize();
    positionExitButton();
}

void CanvasOnlyController::positionExitButton()
{
    if (!m_exitBtn || !m_canvas)
        return;
    m_exitBtn->adjustSize();
    const int margin = 12;
    m_exitBtn->move(std::max(margin, m_canvas->width() - m_exitBtn->width() - margin), margin);
}

bool CanvasOnlyController::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_canvas && event->type() == QEvent::Resize && m_active)
        positionExitButton();
    return QObject::eventFilter(watched, event);
}

namespace {

    CanvasOnlyController *controllerFor(const AppContext &ctx)
    {
        return CanvasOnlyController::forWindow(ctx.window, ctx.canvas);
    }

} // namespace

WP_REGISTER_COMMAND({ "view.canvasOnly",
    QT_TRANSLATE_NOOP("wp::Commands", "Canvas-Only Mode"), "View", 410, "Shift+Tab",
    [](const AppContext &c) {
        if (auto *ctrl = controllerFor(c))
            ctrl->toggleCanvasOnly();
    },
    [](const AppContext &c) { return c.window != nullptr; },
    [](const AppContext &c) {
        auto *ctrl = controllerFor(c);
        return ctrl && ctrl->isActive() && !ctrl->isFullScreenMode();
    } })

WP_REGISTER_COMMAND({ "view.fullScreenCanvas",
    QT_TRANSLATE_NOOP("wp::Commands", "Canvas-Only Full Screen"), "View", 420, "F11",
    [](const AppContext &c) {
        if (auto *ctrl = controllerFor(c))
            ctrl->toggleFullScreenCanvas();
    },
    [](const AppContext &c) { return c.window != nullptr; },
    [](const AppContext &c) {
        auto *ctrl = controllerFor(c);
        return ctrl && ctrl->isFullScreenMode();
    } })

} // namespace wp
