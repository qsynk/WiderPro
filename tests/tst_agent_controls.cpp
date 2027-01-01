#include "widgets/kit/Panel.h"
#include "widgets/kit/Kit.h"
#include "agent/Windows.h"
#include "agent/Controls.h"
#include "app/CommandRegistry.h"
#include "canvas/CanvasView.h"
#include "app/Preferences.h"
#include "core/Document.h"
#include "tools/ToolManager.h"

#include <QVBoxLayout>
#include <QSignalSpy>
#include <QPushButton>
#include <QMainWindow>
#include <QMessageBox>
#include <QTest>

using namespace wp;
using namespace wp::agent;

class TestControls : public QObject {
    Q_OBJECT
    int paints = 0;
    bool eventFilter(QObject *, QEvent *event) override
    {
        if (event->type() == QEvent::Paint)
            ++paints;
        return false;
    }
private slots:
    void live()
    {
        Document doc;
        CanvasView canvas(&doc);
        canvas.installEventFilter(this);
        canvas.show();
        QVERIFY(QTest::qWaitForWindowExposed(&canvas));
        paints = 0;
        QVERIFY(
            !draw(doc, "live\nly+ Live\nP 0 0 50 50\nt 1\nP 20 30 900 500\nP 10 50 50 20", &canvas)
                .error);
        QVERIFY(paints >= 3);
        QCOMPARE(doc.undoStack()->count(), 1);
        canvas.showMinimized();
        QVERIFY(!draw(doc, "live\nfr 2\nP 50 50 20 20", &canvas).error);
        QCOMPARE(doc.currentDrawing()->layer(ArtLayer::Line).strokes.size(), 1);
        QVERIFY(draw(doc, "P 10 10 20 20\nt -5", &canvas).error);
        QCOMPARE(doc.undoStack()->count(), 2);
    }

    void discovery()
    {
        Document doc;
        CanvasView canvas(&doc);
        ToolManager tools(&doc, &canvas);
        canvas.setToolManager(&tools);
        AppContext ctx { &doc, &tools, &canvas };
        QVERIFY(!tools.tools().isEmpty());
        for (auto *tool : tools.tools()) {
            const auto id = tool->id();
            QVERIFY2(reference(ctx, "tools " + id).text.split('\n').contains(id), qPrintable(id));
            QVERIFY(!control(ctx, "tool " + id)->error);
            QCOMPARE(tools.currentTool(), tool);
        }
        auto cmds = CommandRegistry::commands();
        QVERIFY(!cmds.isEmpty());
        for (const auto &cmd : cmds)
            QVERIFY2(reference(ctx, "cmds " + cmd.id).text.split('\n').contains(cmd.id),
                qPrintable(cmd.id));
        auto check = [&](auto type, QString name) {
            using T = decltype(type);
            for (auto t : T::allTypes()) {
                auto topic = name + " " + QString::number(int(t));
                QString all;
                for (QString suffix;;) {
                    auto r = reference(ctx, topic + suffix);
                    QVERIFY2(!r.error, qPrintable(topic));
                    all += r.text;
                    if (!r.text.contains("more @"))
                        break;
                    suffix = " " + r.text.section(' ', -1);
                }
                for (const auto &s : T::paramSpecs(t))
                    QVERIFY2(all.contains(s.key + " "), qPrintable(topic + " " + s.key));
            }
        };
        check(LayerEffect { }, "fx");
        check(GeneratorSettings { }, "gen");
        qInfo() << tools.tools().size() << "tools" << cmds.size() << "commands"
                << LayerEffect::allTypes().size() << "effects"
                << GeneratorSettings::allTypes().size() << "generators";
        QVERIFY(inspect(ctx, "prefs").text.contains("scene/fps"));
        QVERIFY(!inspect(ctx, "prefs").text.contains("files/"));
        QVERIFY(control(ctx, "set pref.files/library test")->error);
        QVERIFY(control(ctx, "set pref.scene/fps -1")->error);
        QVERIFY(!control(ctx, "onion 2 3 0.25")->error);
        QCOMPARE(doc.onionSkin().next, 3);
        QVERIFY(!control(ctx, "view mirror 1")->error);
        QVERIFY(canvas.isMirrored());
        QVERIFY(!control(ctx, "view mirror 0")->error);
        QVERIFY(!control(ctx, "tool pencil")->error);
        QVERIFY(!draw(doc, "ly+ Ink\nP 0 0 100 100", &canvas).error);
        QVERIFY(control(ctx, "tablet 1 2 3 92 0 0 5")->error);
        QVERIFY(!control(ctx, "tablet 20 20 4 10 20 15 5 240 300 8 15 25 45 5")->error);
        QCOMPARE(doc.currentDrawing()->layer(ArtLayer::Line).strokes.size(), 2);
    }
    void approvals()
    {
        Document doc;
        QMainWindow desktop;
        AppContext ctx { &doc, nullptr, nullptr, nullptr, &desktop };
        QVERIFY(control(ctx, "set pref.pen/pressureCurve [[0,0],[1,2]]")->error);
        // Who wants to be asked is asked.
        Preferences::instance()->setValue("mcp/ask", true);
        QVERIFY(control(ctx, "set pref.scene/fps 25")->text.contains("pending"));
        auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
        QVERIFY(box);
        box->reject();
        QVERIFY(!QApplication::activeModalWidget());
        // Otherwise it happens at once, except what only the person may decide.
        Preferences::instance()->setValue("mcp/ask", false);
        QCOMPARE(control(ctx, "set pref.scene/fps 25")->text, QString("ok"));
        QTRY_COMPARE(Preferences::instance()->defaultFps(), 25.0);
        QVERIFY(!QApplication::activeModalWidget());
        Preferences::instance()->setValue("scene/fps", 24);
        QVERIFY(control(ctx, "run training.manage")->error);
        QVERIFY(control(ctx, "run window.mcp")->error);
    }

    void edits()
    {
        Document doc;
        AppContext ctx { &doc };
        QVERIFY(!control(ctx, "scene 1920 1080 24 720")->error);
        QCOMPARE(doc.scene().frameCount, 720);
        QVERIFY(!draw(doc, "ly+ Ink\nP 0 0 100 100").error);
        auto id = inspect(ctx, "strokes").text.section(' ', 0, 0);
        auto first = [&] {
            return doc.currentDrawing()->layer(ArtLayer::Line).strokes.first().points.first().pos;
        };
        auto p = first();
        QVERIFY(!control(ctx, "mv " + id + " 2 3")->error);
        QCOMPARE(first(), p + QPointF(2, 3));
        QVERIFY(!control(ctx, "undo")->error);
        QCOMPARE(first(), p);
        auto copy = control(ctx, "dup " + id)->text.section(' ', 1);
        QVERIFY(copy != id && !copy.isEmpty());
        QVERIFY(!control(ctx, "del " + copy)->error);
        QVERIFY(control(ctx, "del " + copy)->error);
        QVERIFY(!control(ctx, "set layer.locked 1")->error);
        QVERIFY(control(ctx, "del " + id)->error);
        QVERIFY(!control(ctx, "set layer.locked 0")->error);
        QVERIFY(!control(ctx, "key 3 x 200 linear")->error);
        QVERIFY(!control(ctx, "cam 720 y 10")->error);
        QVERIFY(control(ctx, "key 3 x nan")->error);
        QVERIFY(!control(ctx, "fx+ " + QString::number(int(LayerEffect::Type::Blur)))->error);
        auto s = LayerEffect::paramSpecs(LayerEffect::Type::Blur).first();
        auto set = "set fx.0." + s.key + " ";
        QVERIFY(control(ctx, set + QString::number(s.max + 1))->error);
        QVERIFY(!control(ctx, set + QString::number(s.min))->error);
        QVERIFY(inspect(ctx, "layer").text.contains("fx.0." + s.key));
        QVERIFY(!control(ctx, "add generator Sky")->error);
        QVERIFY(
            !control(ctx, "gen " + QString::number(int(GeneratorSettings::Type::Gradient)))->error);
    }

    // The program's own sliders, choices and cards, not only those of the toolkit.
    void ownControlsAndCards()
    {
        QMainWindow window;
        window.resize(900, 700);
        window.show();
        auto *card = new kit::Card(&window);
        auto *content = new QWidget;
        auto *rows = new QVBoxLayout(content);
        auto *size = new kit::SliderBar(QStringLiteral("Size"), 0, 50, 5, 0);
        auto *what = new kit::PillRow({ "Lines", "Areas", "Both" }, 0);
        what->setAccessibleName(QStringLiteral("What"));
        auto *chips = new kit::Chips;
        chips->setAccessibleName(QStringLiteral("Group"));
        chips->setItems({ { "p", "Pen", {} }, { "q", "Pencil", {} } });
        auto *go = new QPushButton(QStringLiteral("Convert"));
        for (QWidget *w : { static_cast<QWidget *>(size), static_cast<QWidget *>(what), static_cast<QWidget *>(chips), static_cast<QWidget *>(go) })
            rows->addWidget(w);
        card->setContent(content);
        card->openAt(QRect(100, 100, 10, 10));
        QTest::qWait(30);

        const QString all = agent::operateWindow({}).text;
        QVERIFY2(all.contains("1 Size = 5 (0..50)"), qPrintable(all));
        QVERIFY2(all.contains("2 What = Lines {Lines|Areas|Both}"), qPrintable(all));
        QVERIFY2(all.contains("{Pen|Pencil}"), qPrintable(all));
        QSignalSpy sized(size, &kit::SliderBar::valueChanged), picked(what, &kit::PillRow::picked), pressed(go, &QPushButton::clicked);
        QVERIFY(!agent::operateWindow("1 20").error);
        QCOMPARE(size->value(), 20.0);
        QCOMPARE(sized.count(), 1);
        QVERIFY(agent::operateWindow("1 200").error);
        QVERIFY(!agent::operateWindow("2 both").error);
        QCOMPARE(picked.value(0).value(0).toInt(), 2);
        QVERIFY(agent::operateWindow("2 neither").error);
        QVERIFY(!agent::operateWindow("3 Pencil").error);
        QCOMPARE(chips->current(), QStringLiteral("q"));
        QVERIFY(!agent::operateWindow("Convert").error);
        QTRY_COMPARE(pressed.count(), 1);
        QVERIFY(!agent::operateWindow("close").error);
        QTRY_VERIFY(!card->isVisible());
    }
};

QTEST_MAIN(TestControls)
#include "tst_agent_controls.moc"
