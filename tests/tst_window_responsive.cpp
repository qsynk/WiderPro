// The complete window with a large project: how long does the UI thread stop
// answering while the user draws, scrubs and sends MCP batches, with training
// recording on? This is what "Not Responding" is made of.
//
// Every run prints the longest pause of each action. The limits are loose, so
// that slow and busy machines pass; a return of the old freezes (1 to 18
// seconds per edit) does not.

#include "agent/Mcp.h"
#include "app/CommandRegistry.h"
#include "app/MainWindow.h"
#include "canvas/CanvasView.h"
#include "core/Document.h"
#include "core/Scene.h"
#include "tools/ToolManager.h"

#include <QApplication>
#include <QCheckBox>
#include <QDialog>
#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>
#include <QPushButton>
#include <QStandardPaths>
#include <QTest>
#include <QTimer>
#include <QUndoStack>

using namespace wp;

namespace {

QImage painting(int w, int h, int seed)
{
    QImage img(w, h, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    QPainter p(&img);
    for (int i = 0; i < 80; ++i) {
        p.setBrush(QColor::fromHsv((seed * 13 + i * 31) % 360, 160, 200, 200));
        p.drawEllipse(QPointF((i * 137 + seed * 11) % w, (i * 89 + seed * 5) % h), 30 + i, 20 + i);
    }
    return img;
}

// 168 frames of 3 painted layers. Paintings repeat (by sharing) so that the
// test needs little memory; every drawing is still its own cel.
std::unique_ptr<Scene> paintedCut(int frames, int layers)
{
    constexpr int w = 1920, h = 1080;
    auto scene = Scene::createDefault();
    scene->width = w;
    scene->height = h;
    while (!scene->root->children.empty())
        scene->root->takeChild(0);
    scene->setFrameCount(frames);
    QVector<QImage> images;
    for (int i = 0; i < 24; ++i)
        images.append(painting(w, h, i));
    for (int n = 0; n < layers; ++n) {
        auto l = std::make_unique<Layer>(LayerType::Drawing, QStringLiteral("Paint %1").arg(n));
        l->uid = newUid();
        l->exposure.resize(frames);
        for (int f = 0; f < frames; ++f) {
            Drawing d;
            d.name = QString::number(f + 1);
            BitmapCanvas &b = d.layer(ArtLayer::Line).bitmap;
            b.image = images[(f + n * 7) % images.size()];
            b.origin = QPointF(-w / 2.0, -h / 2.0);
            l->drawings[d.name] = d;
            l->exposure[f] = d.name;
        }
        scene->root->addChild(std::move(l));
    }
    return scene;
}

std::unique_ptr<Scene> longVectorCut(int frames)
{
    auto scene = Scene::createDefault();
    while (!scene->root->children.empty())
        scene->root->takeChild(0);
    scene->setFrameCount(frames);
    auto l = std::make_unique<Layer>(LayerType::Drawing, QStringLiteral("Lines"));
    l->uid = newUid();
    l->artMode.fill(ArtMode::Vector);
    l->exposure.resize(frames);
    for (int f = 0; f < frames; ++f) {
        Drawing d;
        d.name = QString::number(f + 1);
        for (int s = 0; s < 12; ++s) {
            VectorStroke v;
            v.uid = newUid();
            v.color = scene->palettes.palettes.first().swatches.first().id;
            for (int i = 0; i < 24; ++i)
                v.points.append({ QPointF(-400 + i * 30 + f % 50, -200 + s * 20 + (i * i) % 37), 0.7f });
            d.layer(ArtLayer::Line).strokes.append(v);
        }
        l->drawings[d.name] = d;
        l->exposure[f] = d.name;
    }
    scene->root->addChild(std::move(l));
    return scene;
}

// Longest time between two passes of the event loop.
class Pulse : public QObject {
public:
    Pulse()
    {
        m_timer.setInterval(0);
        connect(&m_timer, &QTimer::timeout, this, [this] {
            m_longest = std::max(m_longest, m_clock.nsecsElapsed() / 1e6);
            m_clock.restart();
        });
        m_clock.start();
        m_timer.start();
    }
    // Runs `action`, then the event loop until things settle.
    double measure(const std::function<void()> &action, int settleMs = 400)
    {
        QCoreApplication::processEvents();
        m_longest = 0;
        m_clock.restart();
        action();
        QTest::qWait(settleMs);
        return m_longest;
    }

private:
    QTimer m_timer;
    QElapsedTimer m_clock;
    double m_longest = 0;
};

QString callTool(agent::McpSession &s, const QString &name, const QJsonObject &args)
{
    static int id = 100;
    const QJsonObject msg { { "jsonrpc", "2.0" }, { "id", ++id }, { "method", "tools/call" },
        { "params", QJsonObject { { "name", name }, { "arguments", args } } } };
    return QJsonDocument::fromJson(s.receive(QJsonDocument(msg).toJson(QJsonDocument::Compact)))
        .object()
        .value("result")
        .toObject()
        .value("content")
        .toArray()
        .at(0)
        .toObject()
        .value("text")
        .toString();
}

QString batch(int first, int frames, int perFrame, const QString &layer)
{
    QString script = QStringLiteral("%1\nfr %2\nsz 4\n").arg(layer).arg(first);
    for (int f = 0; f < frames; ++f) {
        if (f)
            script += QStringLiteral("+\n");
        for (int s = 0; s < perFrame; ++s) {
            script += QLatin1Char('S');
            for (int i = 0; i < 6; ++i)
                script += QStringLiteral(" %1 %2 %3")
                              .arg(100 + i * 130)
                              .arg(100 + s * 40 % 700 + (i * f) % 60)
                              .arg(1 + i % 9);
            script += QLatin1Char('\n');
        }
    }
    return script;
}

void startRecording(MainWindow &w)
{
    for (const auto &cmd : CommandRegistry::commands()) {
        if (cmd.id != QLatin1String("training.manage"))
            continue;
        QTimer::singleShot(0, &w, [] {
            auto *dlg = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            if (!dlg)
                return;
            for (auto *box : dlg->findChildren<QCheckBox *>())
                box->setChecked(true);
            for (auto *b : dlg->findChildren<QPushButton *>())
                if (b->text() == QLatin1String("Turn on recording")) {
                    b->click();
                    return;
                }
            dlg->reject();
        });
        cmd.run(w.context());
    }
}

void stroke(MainWindow &w, int n)
{
    ToolManager *tools = w.context().tools;
    ToolEvent e;
    e.button = Qt::LeftButton;
    e.buttons = Qt::LeftButton;
    e.stagePos = QPointF(-300, -200 + n * 30);
    e.pressure = 0.5;
    tools->currentTool()->press(e);
    for (int i = 1; i <= 20; ++i) {
        e.stagePos = QPointF(-300 + i * 30, -200 + n * 30 + (i * i) % 23);
        tools->currentTool()->move(e);
    }
    tools->currentTool()->release(e);
}

} // namespace

class TestWindowResponsive : public QObject {
    Q_OBJECT

    void drive(std::unique_ptr<Scene> scene, const char *name, double limitMs)
    {
        MainWindow w;
        w.resize(1600, 900);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        Document *doc = w.document();
        Pulse pulse;
        QHash<QString, double> pause;
        const auto report = [&](const QString &what, double ms) {
            qInfo("%-14s %-38s longest pause %8.1f ms", name, qPrintable(what), ms);
            pause[what] = ms;
        };

        report("show the project", pulse.measure([&] { doc->resetScene(std::move(scene)); }, 1500));
        doc->setCurrentLayer(doc->scene().root->children.front()->uid);
        w.context().tools->setCurrentTool(QStringLiteral("pencil"));
        double worst = 0;
        for (int f = 1; f <= 20; ++f)
            worst = std::max(worst, pulse.measure([&] { doc->setCurrentFrame(f * 7); }, 20));
        report("scrub to another frame", worst);
        worst = 0;
        for (int i = 0; i < 5; ++i)
            worst = std::max(worst, pulse.measure([&] { stroke(w, i); }, 100));
        report("draw a stroke", worst);

        report("start recording", pulse.measure([&] { startRecording(w); }, 1500));
        worst = 0;
        for (int i = 5; i < 10; ++i)
            worst = std::max(worst, pulse.measure([&] { stroke(w, i); }, 100));
        report("draw a stroke, recording", worst);

        agent::McpSession session(w.context());
        session.receive(R"({"jsonrpc":"2.0","id":1,"method":"initialize","params":{}})");
        // Vector layer: 800 strokes over 40 cels; one cel with 480 strokes.
        QString reply;
        report("MCP 800 strokes, 40 cels, recording", pulse.measure([&] {
            reply = callTool(session, "wp_do", { { "script", batch(1, 40, 20, "ly+ Batch") } });
        }));
        QVERIFY2(reply.startsWith("ok"), qPrintable(reply));
        const QString layer = QStringLiteral("ly %1").arg(doc->currentLayerUid());
        report("MCP 480 strokes in one cel, recording", pulse.measure([&] {
            reply = callTool(session, "wp_do", { { "script", batch(60, 1, 480, layer) } });
        }));
        QVERIFY2(reply.startsWith("ok"), qPrintable(reply));
        report("MCP picture", pulse.measure([&] {
            callTool(session, "wp_see", { { "size", 512 } });
        }));
        report("undo the last batch", pulse.measure([&] { doc->undoStack()->undo(); }));
        for (auto it = pause.cbegin(); it != pause.cend(); ++it)
            QVERIFY2(it.value() < limitMs,
                qPrintable(QStringLiteral("%1: %2 ms").arg(it.key()).arg(it.value())));
        doc->undoStack()->setClean(); // Closing must not ask to save
    }

private slots:
    void initTestCase() { QStandardPaths::setTestModeEnabled(true); }

    void paintedCutStaysResponsive() { drive(paintedCut(168, 3), "168 paintings", 1000); }
    void longCutStaysResponsive() { drive(longVectorCut(2372), "2372 frames", 1000); }
};

QTEST_MAIN(TestWindowResponsive)
#include "tst_window_responsive.moc"
