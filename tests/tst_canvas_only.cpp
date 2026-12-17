#include "app/CommandRegistry.h"
#include "app/MainWindow.h"
#include "app/shell/CanvasOnlyMode.h"
#include "app/shell/ToolOptionsBar.h"
#include "app/shell/TopBar.h"
#include "canvas/CanvasView.h"

#include <QDockWidget>
#include <QStatusBar>
#include <QToolBar>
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

        // Snapshot exact initial visibility of docks, toolbars, topBar, optionsBar, statusBar.
        QDockWidget *layersDock = win.panelDock(QStringLiteral("layers"));
        QDockWidget *guidesDock = win.panelDock(QStringLiteral("guides"));
        QVERIFY(layersDock != nullptr);
        QVERIFY(guidesDock != nullptr);
        layersDock->show();
        guidesDock->hide();

        const bool topBarWasShown = !win.topBar()->isHidden();
        const bool optBarWasShown = !win.optionsBar()->isHidden();
        const bool layersWasShown = !layersDock->isHidden();
        const bool guidesWasShown = !guidesDock->isHidden();
        QVERIFY(topBarWasShown);
        QVERIFY(optBarWasShown);
        QVERIFY(layersWasShown);
        QVERIFY(!guidesWasShown);

        CanvasOnlyController *ctrl = CanvasOnlyController::forWindow(&win, win.canvas());
        QVERIFY(ctrl != nullptr);
        QVERIFY(!ctrl->isActive());

        // Enter Canvas-Only Mode: all chrome hidden, canvas stays visible, exit pill shown.
        ctrl->toggleCanvasOnly();
        QVERIFY(ctrl->isActive());
        QVERIFY(!ctrl->isFullScreenMode());
        QVERIFY(win.topBar()->isHidden());
        QVERIFY(win.optionsBar()->isHidden());
        QVERIFY(layersDock->isHidden());
        QVERIFY(guidesDock->isHidden());
        QVERIFY(!win.canvas()->isHidden());
        QVERIFY(ctrl->exitButton() != nullptr);
        QVERIFY(!ctrl->exitButton()->isHidden());

        // Clicking exit button restores exact prior state (layers shown, guides still hidden!).
        ctrl->exitButton()->click();
        QVERIFY(!ctrl->isActive());
        QCOMPARE(!win.topBar()->isHidden(), topBarWasShown);
        QCOMPARE(!win.optionsBar()->isHidden(), optBarWasShown);
        QCOMPARE(!layersDock->isHidden(), layersWasShown);
        QCOMPARE(!guidesDock->isHidden(), guidesWasShown);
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
