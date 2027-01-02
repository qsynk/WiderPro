// Responsiveness with large projects: opening, saving, recording and MCP
// batches must not stall the UI thread. The scenes are shaped like real ones
// that froze the app: a cut with a different full-frame painting on every
// frame of three layers, and a long cut with thousands of vector cels.
//
// Times are printed on every run. The assertions compare work done, or the
// cost of one step in a large project against the same step in a small one, so
// they hold on slow and loaded machines.

#include "PerfSupport.h"

#include "agent/Journal.h"
#include "agent/Mcp.h"
#include "agent/Store.h"
#include "core/Document.h"
#include "core/DrawingDelta.h"
#include "io/ProjectContainer.h"
#include "io/ProjectIO.h"
#include "render/Renderer.h"
#include "tools/ToolManager.h"

#include <QCryptographicHash>
#include <QDataStream>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>
#include <QTemporaryDir>
#include <QTest>
#include <QThread>
#include <QUndoStack>

using namespace wp;

namespace {

// A painted frame: gradients, shapes and noise, so PNG has real work to do.
QImage painting(int w, int h, int seed)
{
    QImage img(w, h, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing);
    QLinearGradient sky(0, 0, w, h);
    sky.setColorAt(0, QColor::fromHsv((seed * 7) % 360, 120, 230));
    sky.setColorAt(1, QColor::fromHsv((seed * 7 + 90) % 360, 180, 150));
    p.fillRect(img.rect(), sky);
    for (int i = 0; i < 60; ++i) {
        p.setBrush(QColor::fromHsv((seed * 13 + i * 31) % 360, 160, 200, 180));
        p.setPen(QPen(Qt::black, 1 + i % 5));
        p.drawEllipse(QPointF((i * 137 + seed * 11) % w, (i * 89 + seed * 5) % h), 20 + i * 2, 15 + i);
    }
    p.end();
    quint32 r = quint32(seed) * 2654435761u + 1u;
    for (int y = h / 3; y < h / 2; ++y) {
        auto *row = reinterpret_cast<QRgb *>(img.scanLine(y));
        for (int x = 0; x < w; x += 2) {
            r = r * 1664525u + 1013904223u;
            row[x] = qRgba(r >> 24, (r >> 16) & 255, (r >> 8) & 255, 255);
        }
    }
    return img;
}

std::unique_ptr<Scene> bitmapCut(int frames, int layers, int w, int h)
{
    auto scene = Scene::createDefault();
    scene->width = w;
    scene->height = h;
    while (!scene->root->children.empty())
        scene->root->takeChild(0);
    scene->setFrameCount(frames);
    for (int n = 0; n < layers; ++n) {
        auto l = std::make_unique<Layer>(LayerType::Drawing, QStringLiteral("Paint %1").arg(n));
        l->uid = newUid();
        l->exposure.resize(frames);
        for (int f = 0; f < frames; ++f) {
            Drawing d;
            d.name = QString::number(f + 1);
            BitmapCanvas &b = d.layer(ArtLayer::Line).bitmap;
            b.setImage(painting(w, h, n * 1000 + f));
            b.origin = QPointF(-w / 2.0, -h / 2.0);
            l->drawings[d.name] = d;
            l->exposure[f] = d.name;
        }
        scene->root->addChild(std::move(l));
    }
    return scene;
}

std::unique_ptr<Scene> vectorCut(int frames, int strokesPerCel)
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
        for (int s = 0; s < strokesPerCel; ++s) {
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

struct Clock {
    explicit Clock(const char *what)
        : m_what(what)
    {
        m_t.start();
    }
    double ms() const { return m_t.nsecsElapsed() / 1e6; }
    ~Clock() { qInfo("%-52s %9.1f ms", m_what, ms()); }

private:
    const char *m_what;
    QElapsedTimer m_t;
};

bool samePixels(const Scene &a, const Scene &b, int frame)
{
    return Renderer::renderFrame(a, frame, 0.25) == Renderer::renderFrame(b, frame, 0.25);
}

QJsonObject callTool(agent::McpSession &s, const QString &name, const QJsonObject &args)
{
    static int id = 100;
    const QJsonObject msg { { "jsonrpc", "2.0" }, { "id", ++id }, { "method", "tools/call" },
        { "params", QJsonObject { { "name", name }, { "arguments", args } } } };
    return QJsonDocument::fromJson(s.receive(QJsonDocument(msg).toJson(QJsonDocument::Compact)))
        .object()
        .value("result")
        .toObject();
}

void initialize(agent::McpSession &s)
{
    s.receive(R"({"jsonrpc":"2.0","id":1,"method":"initialize","params":{}})");
}

QString strokes(int first, int frames, int perFrame)
{
    QString script = QStringLiteral("ly+ Batch\nfr %1\nsz 4\n").arg(first);
    for (int f = 0; f < frames; ++f) {
        if (f)
            script += QStringLiteral("+\n");
        for (int s = 0; s < perFrame; ++s) {
            script += QLatin1Char('S');
            for (int i = 0; i < 6; ++i)
                script += QStringLiteral(" %1 %2 %3").arg(100 + i * 130).arg(100 + s * 40 + (i * f) % 60).arg(1 + i % 9);
            script += QLatin1Char('\n');
        }
    }
    return script;
}

} // namespace

class TestLargeProject : public QObject {
    Q_OBJECT

private slots:
    // Pictures sit in several places of the file (cels, masks, references,
    // the colour model); each must come back where it was.
    void everyPictureReturnsToItsPlace()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath("all.wpro");
        auto scene = bitmapCut(3, 2, 64, 48);
        scene->colourModel = { painting(20, 10, 900), "model" };
        Layer *top = scene->drawingLayers().first();
        top->mask = LayerMask {};
        top->mask->art.bitmap.setImage(painting(64, 48, 901));
        Drawing &cel = *top->drawingAt(1);
        cel.references.append({ "ref", painting(12, 12, 902), .5, true });
        cel.subArt[77].bitmap.setImage(painting(16, 8, 903));
        cel.name = top->drawingNameAt(1);
        QString error;
        QVERIFY2(io::saveScene(*scene, path, &error), qPrintable(error));
        const auto check = [&](const Scene &back) {
            const auto same = [](const QImage &a, const QImage &b) {
                return a.convertToFormat(QImage::Format_ARGB32)
                    == b.convertToFormat(QImage::Format_ARGB32);
            };
            QVERIFY(same(back.colourModel.image, scene->colourModel.image));
            const Layer *l = back.drawingLayers().first();
            QVERIFY(l->mask);
            QVERIFY(same(l->mask->art.bitmap.image(), top->mask->art.bitmap.image()));
            const Drawing *d = l->drawingAt(1);
            QVERIFY(d && d->references.size() == 1 && d->subArt.count(77));
            QVERIFY(same(d->references[0].image, cel.references[0].image));
            QVERIFY(same(d->subArt.at(77).bitmap.image(), cel.subArt.at(77).bitmap.image()));
            for (int n = 0; n < 2; ++n)
                for (int f = 0; f < 3; ++f)
                    QVERIFY(same(back.drawingLayers()[n]->drawingAt(f)->layer(ArtLayer::Line).bitmap.image(),
                        scene->drawingLayers()[n]->drawingAt(f)->layer(ArtLayer::Line).bitmap.image()));
        };
        auto back = io::loadScene(path, &error);
        QVERIFY2(back, qPrintable(error));
        check(*back);

        // The older, all-text files.
        QVERIFY2(io::saveSceneText(*scene, path, &error), qPrintable(error));
        QVERIFY(back = io::loadScene(path, &error));
        check(*back);
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QByteArray good = file.readAll();
        file.close();
        const auto put = [&](const QByteArray &bytes) {
            QFile f(path);
            return f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size();
        };
        // The order older versions wrote (checksum before the version) and a
        // file reformatted by another program still open.
        auto obj = QJsonDocument::fromJson(good).object();
        QVERIFY(put(QJsonDocument(obj).toJson(QJsonDocument::Compact)));
        QVERIFY(back = io::loadScene(path, &error));
        check(*back);
        QVERIFY(put(QJsonDocument(obj).toJson(QJsonDocument::Indented)));
        QVERIFY(back = io::loadScene(path, &error));
        check(*back);
        // One changed character is noticed.
        QByteArray bad = good;
        bad.replace("\"ref\"", "\"rex\"");
        QVERIFY(bad != good && put(bad));
        QVERIFY(!io::loadScene(path, &error));
        // A cancelled or impossible save leaves the previous file alone.
        QVERIFY(put(good));
        QVERIFY(!io::saveScene(*scene, path, &error, [](double) { return false; }));
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), good);
    }

    void undoOfPaintingIsSmallAndExact()
    {
        Document doc;
        doc.resetScene(Scene::createDefault());
        const Uid uid = doc.currentLayerUid();
        Drawing d;
        d.name = QStringLiteral("paint");
        std::vector<QImage> states;
        std::vector<QPointF> origins;
        auto remember = [&]() {
            const Drawing *now = doc.scene().findLayer(uid)->findDrawing(d.name);
            states.push_back(now->layer(ArtLayer::Line).bitmap.image().copy());
            origins.push_back(now->layer(ArtLayer::Line).bitmap.origin);
        };
        doc.setDrawing(uid, d, "empty");
        remember();
        const int base = doc.undoStack()->index();
        // The canvas appears, grows to all sides, and is cleared.
        for (const QPointF &at : { QPointF(0, 0), QPointF(300, 40), QPointF(-500, -200), QPointF(10, 700) }) {
            Drawing next = *doc.scene().findLayer(uid)->findDrawing(d.name);
            BitmapCanvas &b = next.layer(ArtLayer::Line).bitmap;
            QVERIFY(b.ensureCovers(QRectF(at, QSizeF(60, 50))));
            QPainter p(&b.edit());
            p.setRenderHint(QPainter::Antialiasing);
            p.setBrush(QColor(200, 40, 90, 180));
            p.drawEllipse(QRectF(b.toPixel(at), QSizeF(50, 40)));
            p.end();
            doc.setDrawing(uid, next, "paint");
            remember();
        }
        Drawing cleared = *doc.scene().findLayer(uid)->findDrawing(d.name);
        cleared.layer(ArtLayer::Line).bitmap = {};
        doc.setDrawing(uid, cleared, "clear");
        remember();
        auto check = [&](size_t i) {
            const BitmapCanvas &b = doc.scene().findLayer(uid)->findDrawing(d.name)->layer(ArtLayer::Line).bitmap;
            return b.size() == states[i].size() && b.image() == states[i]
                && (states[i].isNull() || b.origin == origins[i]);
        };
        for (int round = 0; round < 2; ++round) {
            for (size_t i = states.size() - 1; i-- > 0;) {
                doc.undoStack()->undo();
                QVERIFY2(check(i), qPrintable(QStringLiteral("undo to %1").arg(i)));
            }
            QCOMPARE(doc.undoStack()->index(), base);
            for (size_t i = 1; i < states.size(); ++i) {
                doc.undoStack()->redo();
                QVERIFY2(check(i), qPrintable(QStringLiteral("redo to %1").arg(i)));
            }
        }
    }

    void undoKeepsOnlyChangedPixels()
    {
        Document doc;
        doc.resetScene(bitmapCut(1, 1, 1920, 1080));
        const Uid layer = doc.scene().drawingLayers().first()->uid;
        const auto pixels = [&] { return doc.layer(layer)->drawingAt(0)->layer(ArtLayer::Line).bitmap.image().copy(); };
        QVector<QImage> states { pixels() };
        for (int i = 0; i < 12; ++i) {
            Drawing d = *doc.layer(layer)->drawingAt(0);
            QPainter(&d.layer(ArtLayer::Line).bitmap.edit()).fillRect(100 + i * 90, 200 + i * 30, 80, 60, QColor(i * 20, 30, 200));
            doc.setDrawing(layer, d, "stroke");
            states << pixels();
        }
        // A stroke over the whole picture and one that also grows the canvas.
        Drawing d = *doc.layer(layer)->drawingAt(0);
        d.layer(ArtLayer::Line).bitmap.edit().fill(Qt::darkGreen);
        doc.setDrawing(layer, d, "fill");
        states << pixels();
        d.layer(ArtLayer::Line).bitmap.setImage(painting(2000, 1200, 5));
        doc.setDrawing(layer, d, "grow");
        states << pixels();
        for (int round = 0; round < 2; ++round) {
            for (int i = int(states.size()) - 2; i >= 0; --i) {
                doc.undoStack()->undo();
                QVERIFY2(pixels() == states[i], qPrintable(QString("undo to %1").arg(i)));
            }
            for (int i = 1; i < states.size(); ++i) {
                doc.undoStack()->redo();
                QVERIFY2(pixels() == states[i], qPrintable(QString("redo to %1").arg(i)));
            }
        }
        const Drawing before = *doc.layer(layer)->drawingAt(0);
        Drawing after = before;
        QPainter(&after.layer(ArtLayer::Line).bitmap.edit()).fillRect(10, 10, 50, 40, Qt::red);
        QVERIFY(DrawingDelta(before, after).imageBytes() <= 2 * 50 * 40 * 4);
    }

    // Every step of a recording rebuilds the exact picture, whichever thread
    // wrote it: strokes, undo, deleted and renamed cels, layers, timelines.
    void replayIsExact()
    {
        for (const bool background : { false, true }) {
            Document doc;
            doc.resetScene(bitmapCut(4, 2, 320, 180));
            AppContext ctx;
            ctx.doc = &doc;
            QVector<agent::Step> log;
            QVector<QImage> shown;
            QThread thread;
            QObject worker;
            worker.moveToThread(&thread);
            thread.start();
            agent::Journal::Executor run;
            if (background)
                run = [&](std::function<void()> job) {
                    QMetaObject::invokeMethod(&worker, std::move(job), Qt::QueuedConnection);
                };
            {
                agent::Journal journal(ctx, [&](const agent::Step &s) { log << s; return true; }, run);
                const auto note = [&] {
                    journal.note("shown");
                    shown << Renderer::renderFrame(doc.scene(), doc.currentFrame());
                };
                const Uid layer = doc.scene().drawingLayers().first()->uid;
                note();
                for (int i = 0; i < 6; ++i) {
                    doc.setCurrentFrame(i % 4);
                    Drawing d = *doc.layer(layer)->drawingAt(i % 4);
                    QPainter(&d.layer(ArtLayer::Line).bitmap.edit()).fillRect(20 * i, 15, 30, 40, QColor(255, 40 * i, 0, 90));
                    doc.setDrawing(layer, d, "stroke");
                    note();
                }
                doc.undoStack()->undo();
                note();
                doc.undoStack()->redo();
                note();
                doc.removeLayer(layer);
                note();
                doc.undoStack()->undo();
                note();
                journal.checkpoint("later");
                note();
                doc.undoStack()->setIndex(0);
                note();
                QVERIFY(journal.good());
            }
            // Jobs still queued run before the thread stops.
            QMetaObject::invokeMethod(&worker, [&] { thread.quit(); }, Qt::QueuedConnection);
            thread.wait();
            int next = 0;
            agent::Replay replay;
            for (const auto &step : log) {
                QVERIFY2(replay.apply(step), qPrintable(step.action));
                if (step.action != "shown")
                    continue;
                const auto scene = replay.scene(step.frame);
                QVERIFY(scene);
                QCOMPARE(Renderer::renderFrame(*scene, step.frame), shown.at(next));
                const auto whole = io::sceneFromJson(QJsonDocument::fromJson(replay.project()).object());
                QVERIFY(whole);
                QCOMPARE(whole->drawingLayers().size(), scene->drawingLayers().size());
                ++next;
            }
            QCOMPARE(next, shown.size());
            // A stroke stores its pixels, not the picture.
            for (const auto &step : log)
                if (step.action.startsWith("edit") && !step.checkpoint)
                    QVERIFY2(step.delta.size() < 320 * 180 * 2, qPrintable(QString::number(step.delta.size())));
        }
    }

    // Recordings made before the current format still replay.
    void olderRecordingsReplay()
    {
        auto scene = vectorCut(3, 2);
        const auto text = [&] {
            return QJsonDocument(io::replayCheckpoint(*scene)).toJson(QJsonDocument::Compact);
        };
        const auto sha = [](const QByteArray &b) { return QCryptographicHash::hash(b, QCryptographicHash::Sha256); };
        const QByteArray first = text();
        scene->name = "renamed";
        const QByteArray second = text();
        qsizetype a = 0, b = 0;
        while (first[a] == second[a])
            ++a;
        while (b < qMin(first.size(), second.size()) - a && first[first.size() - 1 - b] == second[second.size() - 1 - b])
            ++b;
        QByteArray delta;
        QDataStream(&delta, QIODevice::WriteOnly) << quint32(a) << quint32(b);
        delta += second.mid(a, second.size() - a - b);
        agent::Step one, two, three;
        one.number = 1;
        one.checkpoint = true;
        one.delta = first;
        one.hash = sha(first);
        two.number = 2;
        two.delta = delta;
        two.hash = sha(second);
        three.number = 3;
        three.hash = two.hash;
        agent::Replay replay;
        QVERIFY(replay.apply(one) && replay.apply(two) && replay.apply(three));
        QCOMPARE(replay.project(), second);
        QVERIFY(replay.scene(0));
    }

    void saveOpenAndResave()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath("cut.wpro");
        auto scene = bitmapCut(24, 3, 1920, 1080);
        QString error;
        double first = 0, again = 0;
        io::SaveCache cache;
        io::SaveStats stats;
        {
            Clock c("bitmap cut (72 paintings): first save");
            QVERIFY2(io::saveProject(*scene, path, { &cache }, &error), qPrintable(error));
            first = c.ms();
        }
        qInfo("file size %.1f MB", QFileInfo(path).size() / 1e6);
        // One changed painting: the other 71 must not be encoded again.
        {
            QPainter p(&scene->drawingLayers().first()->drawingAt(0)->layer(ArtLayer::Line).bitmap.edit());
            p.fillRect(100, 100, 300, 300, Qt::red);
        }
        {
            Clock c("bitmap cut: save again after one stroke");
            io::SaveOptions options { &cache };
            options.stats = &stats;
            QVERIFY2(io::saveProject(*scene, path, options, &error), qPrintable(error));
            again = c.ms();
        }
        std::unique_ptr<Scene> back;
        {
            Clock c("bitmap cut: open");
            back = io::loadScene(path, &error);
        }
        QVERIFY2(back, qPrintable(error));
        QVERIFY(samePixels(*scene, *back, 0));
        QVERIFY(samePixels(*scene, *back, 23));
        // Counted, because the disk of a busy machine makes times meaningless.
        QCOMPARE(stats.copied, 71);
        if (wptest::perfStrict())
            QVERIFY2(again < first * 0.6, qPrintable(QStringLiteral("%1 vs %2 ms").arg(again).arg(first)));
    }

    void longVectorCut()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath("long.wpro");
        auto scene = vectorCut(2372, 12);
        QString error;
        {
            Clock c("2372 vector cels: save");
            QVERIFY2(io::saveScene(*scene, path, &error), qPrintable(error));
        }
        qInfo("file size %.1f MB", QFileInfo(path).size() / 1e6);
        std::unique_ptr<Scene> back;
        {
            Clock c("2372 vector cels: open");
            back = io::loadScene(path, &error);
        }
        QVERIFY2(back, qPrintable(error));
        QVERIFY(samePixels(*scene, *back, 2371));
    }

    // Recording one edit must cost what the edit costs, not what the project
    // costs: a step in a large cut may take only a little longer than in a
    // small one.
    void recordingCostFollowsTheEdit()
    {
        auto perStep = [](std::unique_ptr<Scene> scene, const char *name) {
            Document doc;
            doc.resetScene(std::move(scene));
            QTemporaryDir dir;
            agent::Store store(dir.filePath("r.sqlite"), true);
            AppContext ctx;
            ctx.doc = &doc;
            QElapsedTimer t;
            t.start();
            agent::Journal journal(ctx,
                [&](const agent::Step &s) { return store.append(s, doc.scene(), "Construction"); });
            qInfo("%-34s start recording  %9.1f ms", name, t.nsecsElapsed() / 1e6);
            const Uid layer = doc.scene().drawingLayers().first()->uid;
            t.restart();
            const int steps = 5;
            for (int i = 0; i < steps; ++i) {
                Drawing d = *doc.layer(layer)->drawingAt(i);
                VectorStroke v;
                v.uid = newUid();
                v.points = { { QPointF(0, 0), 1.f }, { QPointF(100 + i, 50), 1.f } };
                d.layer(ArtLayer::Line).strokes.append(v);
                doc.setDrawing(layer, d, "edit");
            }
            const double ms = t.nsecsElapsed() / 1e6 / steps;
            qInfo("%-34s one recorded edit %8.1f ms", name, ms);
            if (!journal.good())
                qFatal("recording failed");
            return ms;
        };
        const double small = perStep(bitmapCut(5, 1, 1920, 1080), "5 paintings");
        const double large = perStep(bitmapCut(20, 3, 1920, 1080), "60 paintings");
        const double cels = perStep(vectorCut(2372, 12), "2372 vector cels");
        QVERIFY2(large < small * 3 + 15, qPrintable(QStringLiteral("%1 vs %2 ms").arg(large).arg(small)));
        QVERIFY2(cels < small * 3 + 15, qPrintable(QStringLiteral("%1 vs %2 ms").arg(cels).arg(small)));
    }

    void mcpBatchesInALongCut()
    {
        auto batch = [](std::unique_ptr<Scene> scene, const char *name) {
            Document doc;
            doc.resetScene(std::move(scene));
            ToolManager tools(&doc, nullptr);
            AppContext ctx;
            ctx.doc = &doc;
            ctx.tools = &tools;
            agent::McpSession session(ctx);
            initialize(session);
            QElapsedTimer t;
            t.start();
            const auto reply = callTool(session, "wp_do", { { "script", strokes(1, 40, 20) } });
            const double ms = t.nsecsElapsed() / 1e6;
            qInfo("%-34s 800 strokes over 40 frames %8.1f ms", name, ms);
            const QString text = reply.value("content").toArray().at(0).toObject().value("text").toString();
            if (!text.startsWith("ok 800"))
                qFatal("batch failed: %s", qPrintable(text));
            t.restart();
            for (int i = 0; i < 200; ++i)
                callTool(session, "wp_get", { { "what", "scene" } });
            qInfo("%-34s wp_get round trip          %8.3f ms", name, t.nsecsElapsed() / 1e6 / 200);
            t.restart();
            callTool(session, "wp_see", { { "size", 512 } });
            qInfo("%-34s wp_see 512                 %8.1f ms", name, t.nsecsElapsed() / 1e6);
            t.restart();
            doc.undoStack()->undo();
            qInfo("%-34s undo the batch             %8.1f ms", name, t.nsecsElapsed() / 1e6);
            return ms;
        };
        const double small = batch(vectorCut(48, 12), "48 frames");
        const double large = batch(vectorCut(2372, 12), "2372 frames");
        QVERIFY2(large < small * 2 + 50, qPrintable(QStringLiteral("%1 vs %2 ms").arg(large).arg(small)));
    }
};

QTEST_MAIN(TestLargeProject)
#include "tst_large_project.moc"
