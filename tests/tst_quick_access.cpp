// The artist's own grid of commands (G76).
#include "app/ActionManager.h"
#include "app/Preferences.h"
#include "panels/quick/QuickPanel.h"

#include <QAbstractButton>
#include <QSettings>
#include <QStandardPaths>
#include <QtTest>

using namespace wp;

class tst_QuickAccess : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { QStandardPaths::setTestModeEnabled(true); }

    void showsWhatWasChosenAndRunsIt()
    {
        int runs = 0;
        QObject owner;
        QAction *a = ActionManager::instance()->add(
            QStringLiteral("test.first"), QStringLiteral("&First..."), {}, QStringLiteral("Test"), &owner);
        ActionManager::instance()->add(
            QStringLiteral("test.second"), QStringLiteral("Second"), {}, QStringLiteral("Test"), &owner);
        connect(a, &QAction::triggered, this, [&runs] { ++runs; });
        QuickPanel::setFavourites({});
        QuickPanel panel;
        panel.resize(240, 400);
        panel.show();
        QuickPanel::setFavourites({ QStringLiteral("test.first"), QStringLiteral("gone.command"),
            QStringLiteral("test.second") });
        QTRY_VERIFY(panel.findChild<QAbstractButton *>(QStringLiteral("test.second")));
        auto *first = panel.findChild<QAbstractButton *>(QStringLiteral("test.first"));
        auto *second = panel.findChild<QAbstractButton *>(QStringLiteral("test.second"));
        QTRY_VERIFY(first->isVisible());
        // Three columns fit into a narrow panel, in the order they were chosen.
        QTRY_VERIFY(second->x() > first->x());
        QCOMPARE(second->y(), first->y());
        first->click();
        QCOMPARE(runs, 1);
        QuickPanel::setFavourites({});
    }
};

QTEST_MAIN(tst_QuickAccess)
#include "tst_quick_access.moc"
