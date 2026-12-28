#include "app/CommandRegistry.h"
#include "app/MainWindow.h"
#include "app/shell/CanvasOnlyMode.h"
#include "app/shell/CanvasFrame.h"
#include "app/shell/PanelHost.h"
#include "app/shell/QuickBar.h"
#include "app/shell/ToolStrip.h"
#include "app/shell/TopBar.h"
#include "canvas/CanvasView.h"

#include <QToolButton>
#include <QtTest>

using namespace wp;

class TstCanvasOnly : public QObject {
    Q_OBJECT

private slots:
    void hidesAndRestoresExactChromeVisibility()
    {
        MainWindow win;
        win.show();
        QCoreApplication::processEvents();

        win.panels()->open(QStringLiteral("layers"));
        win.panels()->close(QStringLiteral("guides"));
        const QJsonObject layout = win.panels()->layout();
        const QList<QWidget *> chrome { win.topBar(), win.quickBar(), win.toolStrip(),
            win.canvasFrame()->pill(), win.panels()->panel(QStringLiteral("layers")) };
        for (QWidget *w : chrome)
            QVERIFY(w->isVisible());

        CanvasOnlyController *ctrl = CanvasOnlyController::forWindow(&win, win.canvas());
        QVERIFY(ctrl != nullptr);
        QVERIFY(!ctrl->isActive());

        // Only the canvas and the button that leads back.
        ctrl->toggleCanvasOnly();
        QVERIFY(ctrl->isActive());
        QVERIFY(!ctrl->isFullScreenMode());
        for (QWidget *w : chrome)
            QVERIFY(!w->isVisible());
        QVERIFY(win.canvas()->isVisible());
        QVERIFY(ctrl->exitButton() != nullptr);
        QVERIFY(ctrl->exitButton()->isVisible());

        // Everything comes back as it was, and what was closed stays closed.
        ctrl->exitButton()->click();
        QVERIFY(!ctrl->isActive());
        for (QWidget *w : chrome)
            QVERIFY(w->isVisible());
        QVERIFY(!win.panels()->isOpen(QStringLiteral("guides")));
        QCoreApplication::processEvents();
        QCOMPARE(win.panels()->layout().keys(), layout.keys());
        QVERIFY(ctrl->exitButton()->isHidden());
    }

    void fullScreenToggleAndSwitchBetweenModes()
    {
        MainWindow win;
        win.show();
        QCoreApplication::processEvents();

        CanvasOnlyController *ctrl = CanvasOnlyController::forWindow(&win, win.canvas());
        ctrl->toggleFullScreenCanvas();
        QVERIFY(ctrl->isActive());
        QVERIFY(ctrl->isFullScreenMode());
        QVERIFY(win.topBar()->isHidden());

        // Switching directly to windowed Canvas-Only keeps chrome hidden and clears fullScreen flag.
        ctrl->toggleCanvasOnly();
        QVERIFY(ctrl->isActive());
        QVERIFY(!ctrl->isFullScreenMode());
        QVERIFY(win.topBar()->isHidden());

        // Toggling Canvas-Only again exits completely.
        ctrl->toggleCanvasOnly();
        QVERIFY(!ctrl->isActive());
        QVERIFY(!win.topBar()->isHidden());
    }

    void commandsRegistered()
    {
        bool foundCanvasOnly = false;
        bool foundFullScreen = false;
        for (const CommandInfo &cmd : CommandRegistry::commands()) {
            if (cmd.id == QLatin1String("view.canvasOnly")) {
                foundCanvasOnly = true;
                QCOMPARE(cmd.menu, QStringLiteral("View"));
                QCOMPARE(cmd.order, 410);
                QCOMPARE(cmd.shortcut.text, QStringLiteral("Shift+Tab"));
                QVERIFY(bool(cmd.checked));
            }
            if (cmd.id == QLatin1String("view.fullScreenCanvas")) {
                foundFullScreen = true;
                QCOMPARE(cmd.menu, QStringLiteral("View"));
                QCOMPARE(cmd.order, 420);
                QCOMPARE(cmd.shortcut.text, QStringLiteral("F11"));
                QVERIFY(bool(cmd.checked));
            }
        }
        QVERIFY(foundCanvasOnly);
        QVERIFY(foundFullScreen);
    }
};

QTEST_MAIN(TstCanvasOnly)
#include "tst_canvas_only.moc"
