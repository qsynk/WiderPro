#include "agent/Journal.h"
#include "agent/Wpl.h"
#include "core/Document.h"
#include "io/ProjectIO.h"
#include "render/Renderer.h"

#include <QJsonDocument>
#include <QTest>

using namespace wp;
using namespace wp::agent;
class TestJournal : public QObject {
    Q_OBJECT
private slots:
    void record()
    {
        Document d;
        QVector<Step> log;
        QVERIFY(!Journal::active(&d));
        {
            Journal journal({ &d }, [&](const Step &s) {
                log << s;
                return true;
            });
            QCOMPARE(log.size(), 1);
            {
                AgentScope scope(&d);
                QVERIFY(!draw(d, "ly+ Test\nS 20 30 1 40 50 9\nt 123\n> 30 40").error);
            }
            Replay replay;
            int n = 0;
            for (auto &s : log) {
                QVERIFY(replay.apply(s));
                if (s.pen.isEmpty())
                    continue;
                ++n;
                QVERIFY(s.ai);
                auto pen = Journal::decode(s.pen);
                QCOMPARE(pen.size(), 3);
                QCOMPARE(pen.first().rawPressure, float(1. / 9));
                QCOMPARE(pen.last().timestampMs, 123);
            }
            QCOMPARE(n, 2);
            // A client's strokes arrive in the artwork with their undo step.
            auto scene = io::sceneFromJson(QJsonDocument::fromJson(replay.project()).object());
            QVERIFY(scene);
            for (int f : { 0, 1 })
                QCOMPARE(Renderer::renderFrame(*scene, f, .2), Renderer::renderFrame(d.scene(), f, .2));
            auto end = replay.project();
            d.undoStack()->undo();
            for (int i = replay.number(); i < log.size(); i++)
                QVERIFY(replay.apply(log[i]));
            QVERIFY(end != replay.project());
            d.undoStack()->redo();
            for (int i = replay.number(); i < log.size(); i++)
                QVERIFY(replay.apply(log[i]));
            QCOMPARE(end, replay.project());
            journal.pause(true);
            const auto count = log.size();
            d.setCurrentFrame(5);
            QCOMPARE(count, log.size());
            journal.pause(false);
            QVERIFY(log.last().checkpoint);
            auto corrupt = log.last();
            corrupt.delta.append("x");
            QVERIFY(!replay.apply(corrupt));
            QCOMPARE(end, replay.project());
        }
        QVERIFY(!Journal::active(&d));
    }
    void samples()
    {
        struct Fake : Tool {
            QString id() const override { return "test"; }
            QString name() const override { return "Test"; }
            Category category() const override { return Category(0); }
        } tool;
        Document d;
        tool.setContext(&d, nullptr, nullptr);
        Step saved;
        Journal j({ &d }, [&](auto &s) {
            saved = s;
            return true;
        });
        ToolEvent e;
        e.isTablet = true;
        e.isEraserTip = true;
        e.pressure = .15f;
        e.rawPressure = .32f;
        e.tiltX = -70;
        e.tiltY = 44;
        e.rotation = 359;
        e.modifiers = Qt::ShiftModifier;
        e.stagePos = { -4.555, 188.34 };
        e.timestampMs = 100000000000LL;
        Journal::dispatch(&tool, &Tool::press, e);
        Journal::dispatch(&tool, &Tool::move, e);
        Journal::dispatch(&tool, &Tool::release, e);
        QVERIFY(!saved.ai);
        const auto points = Journal::decode(saved.pen);
        QCOMPARE(points.size(), 3);
        for (const auto &p : points) {
            QCOMPARE(p.stagePos, e.stagePos);
            QCOMPARE(p.tiltX, e.tiltX);
            QCOMPARE(p.tiltY, e.tiltY);
            QCOMPARE(p.rotation, e.rotation);
            QCOMPARE(p.pressure, e.pressure);
            QCOMPARE(p.rawPressure, e.rawPressure);
            QCOMPARE(p.timestampMs, e.timestampMs);
            QCOMPARE(p.modifiers, e.modifiers);
            QVERIFY(p.isEraserTip);
        }
        QVERIFY(Journal::decode(saved.pen.chopped(1)).isEmpty());
    }
};
QTEST_MAIN(TestJournal)
#include "tst_agent_journal.moc"
