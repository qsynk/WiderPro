#include "agent/Mcp.h"
#include "app/MainWindow.h"
#include "app/Preferences.h"
#include "app/shell/Roles.h"
#include "app/shell/ToolStrip.h"
#include "core/Document.h"
#include "widgets/kit/Kit.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QStandardPaths>
#include <QTest>

using namespace wp;

class TestRoleViews : public QObject {
    Q_OBJECT
private slots:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        QCoreApplication::setOrganizationName("widerpro-test");
        QCoreApplication::setApplicationName("tst_role_views");
        Preferences::instance()->settings().clear();
    }

    void eachRoleShowsItsTools()
    {
        MainWindow window;
        window.resize(1600, 1000);
        window.show();
        auto *strip = window.findChild<ToolStrip *>();
        QVERIFY(strip);
        const auto shown = [&](const QString &slot) { return strip->button(slot) && strip->button(slot)->isVisibleTo(strip); };
        window.switchPage("role-paint");
        QVERIFY(shown("fill"));
        QVERIFY(shown("dropper"));
        QVERIFY(!shown("camera"));
        QVERIFY(!shown("shapes"));
        window.switchPage("role-inbetween");
        QVERIFY(shown("lines"));
        QVERIFY(!shown("fill"));
        // Back to an ordinary workspace: as before.
        window.switchPage("animate");
        QVERIFY(shown("fill"));
        QVERIFY(shown("camera"));

        // A client gets there by the command.
        agent::McpSession session(window.context());
        session.call("wp_get", { { "what", "scene" } });
        session.call("wp_do", { { "script", "run shell.page.role-effects" } });
        QTRY_VERIFY(shown("camera") && !shown("brush"));
    }
};

QTEST_MAIN(TestRoleViews)
#include "tst_role_views.moc"
