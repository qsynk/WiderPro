// How long a connected app waits, in a small project and in one as large as a
// long cut. The limits are generous: they catch work that grows with the size of
// the project, not a slow machine.

#include "LargeProject.h"
#include "PerfSupport.h"
#include "agent/Mcp.h"
#include "app/MainWindow.h"
#include "core/Document.h"

#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonObject>
#include <QStandardPaths>
#include <QtTest>

using namespace wp;

class TestSpeed : public QObject {
    Q_OBJECT
    std::unique_ptr<MainWindow> m_window;
    std::unique_ptr<agent::McpSession> m_session;

    double time(const QString &tool, const QJsonObject &args, const char *name, int repeat = 5)
    {
        QVector<double> times;
        QString said;
        for (int i = 0; i < repeat; ++i) {
            QElapsedTimer clock;
            clock.start();
            const QJsonObject out = m_session->call(tool, args);
            times << clock.nsecsElapsed() / 1e6;
            if (out.value("isError").toBool())
                said = out.value("content").toArray().at(0).toObject().value("text").toString();
        }
        std::sort(times.begin(), times.end());
        const double median = times[times.size() / 2];
        qInfo("%-28s %8.2f ms (first %.2f)%s%s", name, median, times.last(), said.isEmpty() ? "" : "  ERROR ",
            qPrintable(said.left(120)));
        return median;
    }
    double run(const QString &script, const char *name, int repeat = 5)
    {
        return time("wp_do", { { "script", script } }, name, repeat);
    }
    double get(const QString &what, const char *name) { return time("wp_get", { { "what", what } }, name); }

    void measure(bool large)
    {
        run("ly+ Bench vec\ntag b\nO 100 100 120 120", "ly+ one shape", 1);
        const double small = run("O 500 500 520 520", "one mark");
        run("move b 1 0", "edit by id");
        const double undo = run("undo", "undo", 3);
        for (const char *what : { "scene", "layers", "frame", "objs", "caps", "mem", "cam", "check", "texts", "sound",
                 "pages", "prefs", "projects" })
            get(what, what);
        QString hundred, thousands;
        for (int i = 0; i < 100; ++i)
            hundred += QString("P %1 %2 %3 %4\n").arg(i * 9).arg(100).arg(i * 9 + 8).arg(200);
        for (int i = 0; i < 5000; ++i)
            thousands += QString("P %1 %2 %3 %4\n").arg((i % 100) * 9).arg(i / 100 * 15).arg((i % 100) * 9 + 8).arg(i / 100 * 15 + 10);
        run(hundred, "100 marks", 3);
        run(thousands, "5000 marks", 1);
        run("move b 1 0", "edit by id among 5000");
        get("objs", "objs among 5000");
        get("check", "check among 5000");
        for (const int size : { 512, 2048 }) {
            const QString name = QString("see %1 unchanged").arg(size);
            time("wp_see", { { "size", size } }, qPrintable(name));
            QVector<double> changed;
            for (int i = 0; i < 3; ++i) {
                run("O 700 700 710 710", "(mark)", 1);
                QElapsedTimer clock;
                clock.start();
                m_session->call("wp_see", { { "size", size } });
                changed << clock.nsecsElapsed() / 1e6;
            }
            std::sort(changed.begin(), changed.end());
            qInfo("see %d after a change          %8.2f ms", size, changed[1]);
        }
        if (large) {
            QVERIFY2(small < wptest::perfLimitMs(25), "a mark takes too long in a large project");
            QVERIFY2(undo < wptest::perfLimitMs(100), "undo takes too long in a large project");
        }
    }

private slots:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        m_window = std::make_unique<MainWindow>();
        m_window->resize(1600, 1000);
        m_window->show();
        m_window->leaveStart();
        m_session = std::make_unique<agent::McpSession>(m_window->context());
    }
    void cleanupTestCase()
    {
        m_session.reset();
        m_window.reset();
    }
    void smallProject()
    {
        m_session->call("wp_do", { { "script", "new animation 800x3200 frames=48 discard" } });
        measure(false);
    }
    void largeProject()
    {
        QElapsedTimer clock;
        clock.start();
        m_window->showProject(wptest::largeProject());
        qInfo("large project made and shown in %.0f ms", clock.nsecsElapsed() / 1e6);
        m_session->call("wp_get", { { "what", "scene" } });
        measure(true);
    }
};

QTEST_MAIN(TestSpeed)
#include "tst_agent_speed.moc"
