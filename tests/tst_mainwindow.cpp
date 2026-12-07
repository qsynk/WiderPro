#include "MainWindow.h"

#include <QAction>
#include <QLabel>
#include <QStatusBar>
#include <QSysInfo>
#include <QTest>

class TestMainWindow : public QObject {
    Q_OBJECT

private slots:
    void hasTitle()
    {
        MainWindow window;
        QCOMPARE(window.windowTitle(), QStringLiteral("WiderPro"));
        auto *title = window.findChild<QLabel *>(QStringLiteral("titleLabel"));
        QVERIFY(title);
        QCOMPARE(title->text(), QStringLiteral("WiderPro"));
    }

    void hasMenuActions()
    {
        MainWindow window;
        QVERIFY(window.findChild<QAction *>(QStringLiteral("quitAction")));
        QVERIFY(window.findChild<QAction *>(QStringLiteral("aboutAction")));
    }

    void buildInfoNamesQtAndCpu()
    {
        const QString info = MainWindow::buildInfo();
        QVERIFY(info.contains(QString::fromLatin1(qVersion())));
        QVERIFY(info.contains(QSysInfo::currentCpuArchitecture()));
    }

    void statusBarShowsVersion()
    {
        MainWindow window;
        QVERIFY(window.statusBar()->currentMessage().contains(QStringLiteral("Version ")));
    }
};

QTEST_MAIN(TestMainWindow)
#include "tst_mainwindow.moc"
