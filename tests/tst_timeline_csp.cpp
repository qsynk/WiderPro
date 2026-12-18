// Timeline and flipping features (G113-G116, G126, G128, G187).

#include "app/CommandRegistry.h"
#include "app/PlaybackController.h"
#include "canvas/CanvasView.h"
#include "core/Document.h"
#include "core/FlipSequence.h"
#include "io/ProjectIO.h"
#include "render/VersionCompare.h"
#include "TestSupport.h"

#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

using namespace wp;

namespace {

VectorStroke lineStroke(ColorId color, QPointF a, QPointF b)
{
    VectorStroke s;
    s.uid = newUid();
    s.type = StrokeType::Pencil;
    s.width = 30;
    s.minWidth = 30;
    s.color = color;
    for (const QPointF &p : { a, b }) {
        StrokePoint sp;
        sp.pos = p;
        s.points.push_back(sp);
    }
    return s;
}

// A layer whose exposure is `cells` ("" = empty), with one empty drawing per distinct name.
Layer *setup(Document &doc, const QStringList &cells)
{
    wptest::useVectorArt(doc);
    Layer *l = doc.currentLayer();
    for (const QString &n : cells)
        if (!n.isEmpty() && !l->findDrawing(n)) {
            Drawing d;
            d.name = n;
            doc.setDrawing(l->uid, d, QStringLiteral("d"));
        }
    QVector<QString> exp(doc.scene().frameCount);
    for (int i = 0; i < cells.size(); ++i)
        exp[i] = cells[i];
    doc.setExposure(l->uid, exp, QStringLiteral("exp"));
    doc.undoStack()->clear();
    return doc.currentLayer();
}

QStringList cellsOf(const Layer *l, int n)
{
    QStringList out;
    for (int i = 0; i < n; ++i)
        out << l->exposure.value(i);
    return out;
}

} // namespace

class TestTimelineCsp : public QObject {
    Q_OBJECT

private slots:
    void loopSelectedCells()
    {
        Document doc;
        PlaybackController player(&doc);
        player.setLoop(false);
        AppContext ctx { &doc, nullptr, nullptr, &player };
        const auto run = [&](const QString &id) {
            for (const auto &cmd : CommandRegistry::commands())
                if (cmd.id == id) {
                    cmd.run(ctx);
                    return;
                }
            QFAIL("Playback command missing");
        };
        doc.setCellSelection({});
        run("anim.loopSelection");
        QVERIFY(!player.isPlaying());
        doc.setCellSelection({ { doc.currentLayerUid() }, 2, 5 });
        run("anim.loopSelection");
        QVERIFY(player.isPlaying());
        QVERIFY(player.loop());
        QCOMPARE(doc.currentFrame(), 2);
        QCOMPARE(player.rangeStart(), 2);
        QCOMPARE(player.rangeEnd(), 5);
        player.lastFrame();
        QCOMPARE(doc.currentFrame(), 5);
        const int last = doc.scene().frameCount - 1;
        doc.setCellSelection({ { doc.currentLayerUid() }, last, last + 10 });
        run("anim.loopSelection");
        QCOMPARE(doc.currentFrame(), last);
        QCOMPARE(player.rangeEnd(), last);
        QCOMPARE(player.rangeStart(), last);
        run("anim.clearRange");
        QCOMPARE(player.rangeStart(), -1);
        QCOMPARE(player.rangeEnd(), -1);
        QVERIFY(player.isPlaying());
        player.stop();
        player.firstFrame();
        QCOMPARE(doc.currentFrame(), 0);
        QCOMPARE(doc.undoStack()->count(), 0);
    }

    // ---- G113 / G114: flip, roll, filters ----------------------------------------
    void flipFramesNeighbourhood()
    {
        Document doc;
        Layer *l = setup(doc, { "1", "1", "2", "2", "3", "4", "4", "5" });
        FlipSettings s;
        s.before = 1;
        s.after = 2;
        // At frame 4 (drawing 3): previous run 2 (frame 2), current 3 (4), next 4 (5), 5 (7)
        QCOMPARE(flipFrames(*l, 4, s), (QVector<int> { 2, 4, 5, 7 }));
        // Hold frames resolve to their run start
        QCOMPARE(flipFrames(*l, 3, s), (QVector<int> { 0, 2, 4, 5 }));
        s.source = FlipSettings::Source::Range;
        s.rangeFrom = 1;
        s.rangeTo = 5;
        QCOMPARE(flipFrames(*l, 4, s), (QVector<int> { 1, 2, 4, 5 }));
        QCOMPARE(rollFrame(*l, 4, -1, MarkFilter::All), 2);
        QCOMPARE(rollFrame(*l, 4, 1, MarkFilter::All), 5);
        QCOMPARE(rollFrame(*l, 4, 0, MarkFilter::All), 4);
        QCOMPARE(rollFrame(*l, 0, -1, MarkFilter::All), -1);
        QCOMPARE(rollFrame(*l, 7, 1, MarkFilter::All), -1);
    }

    void flipModeNeverChangesFrameOrDocument()
    {
        Document doc;
        Layer *l = setup(doc, { "1", "2", "3", "4" });
        doc.setCurrentFrame(1);
        CanvasView canvas(&doc);
        canvas.resize(400, 300);
        const quint64 rev = doc.revision();
        const int undoCount = doc.undoStack()->count();
        QSignalSpy frameSpy(&doc, &Document::currentFrameChanged);
        FlipSettings s;
        s.before = 1;
        s.after = 1;
        s.loop = true;
        QVERIFY(canvas.startFlip(s));
        QVERIFY(canvas.isFlipping());
        QCOMPARE(canvas.flipCount(), 3);
        QCOMPARE(canvas.flipShownFrame(), 1);
        canvas.flipAdvance(1);
        QCOMPARE(canvas.flipShownFrame(), 2);
        canvas.flipAdvance(1);
        QCOMPARE(canvas.flipShownFrame(), 0); // Wraps, loop on
        const QImage shown = canvas.grab().toImage();
        QVERIFY(!shown.isNull());
        QCOMPARE(doc.currentFrame(), 1);
        QCOMPARE(doc.revision(), rev);
        QCOMPARE(doc.undoStack()->count(), undoCount);
        QCOMPARE(frameSpy.count(), 0);
        canvas.stopFlip();
        QVERIFY(!canvas.isFlipping());
        QCOMPARE(canvas.flipShownFrame(), -1);
        QCOMPARE(doc.currentFrame(), 1);
        Q_UNUSED(l);

        // Without looping the flip ends by itself.
        s.loop = false;
        QVERIFY(canvas.startFlip(s)); // Starts on the current drawing (index 1 of 3)
        canvas.flipAdvance(1);
        QVERIFY(canvas.isFlipping());
        QCOMPARE(canvas.flipShownFrame(), 2);
        canvas.flipAdvance(1);
        QVERIFY(!canvas.isFlipping());
        QCOMPARE(doc.currentFrame(), 1);
    }

    void flipOverlayLeavesCachesExact()
    {
        CanvasView::setCacheVerification(true);
        auto off = qScopeGuard([] { CanvasView::setCacheVerification(false); });
        const int before = CanvasView::cacheMismatches();
        Document doc;
        Layer *l = setup(doc, { "1", "2", "3" });
        Drawing d = *l->findDrawing("2");
        d.layer(ArtLayer::Line).strokes.push_back(
            lineStroke(doc.currentColor(), QPointF(-200, 0), QPointF(200, 0)));
        doc.setDrawing(l->uid, d, QStringLiteral("stroke"));
        doc.setCurrentFrame(0);
        CanvasView canvas(&doc);
        canvas.resize(500, 350);
        (void)canvas.grab();
        const QImage plain = canvas.grab().toImage();
        FlipSettings s;
        QVERIFY(canvas.startFlip(s));
        canvas.flipSetIndex(1); // drawing "2" with the stroke
        const QImage flipped = canvas.grab().toImage();
        QVERIFY(flipped != plain);
        canvas.stopFlip();
        const QImage after = canvas.grab().toImage();
        QCOMPARE(after, plain); // Normal view restored exactly
        QCOMPARE(CanvasView::cacheMismatches(), before);
    }

    void rollShowsPreviousCurrentNext()
    {
        Document doc;
        setup(doc, { "1", "1", "2", "3" });
        doc.setCurrentFrame(2);
        CanvasView canvas(&doc);
        canvas.resize(300, 200);
        QVERIFY(canvas.startRoll());
        QVERIFY(canvas.isRolling());
        QCOMPARE(canvas.flipShownFrame(), 2);
        canvas.setRollOffset(-1);
        QCOMPARE(canvas.flipShownFrame(), 0);
        canvas.setRollOffset(1);
        QCOMPARE(canvas.flipShownFrame(), 3);
        canvas.setRollOffset(0);
        QCOMPARE(canvas.flipShownFrame(), 2);
        // Scrub with a drag: 2 steps right of the start.
        QTest::mousePress(&canvas, Qt::LeftButton, {}, QPoint(100, 100));
        QTest::mouseMove(&canvas, QPoint(100 + 24, 100));
        QCOMPARE(canvas.flipShownFrame(), 3);
        QTest::mouseMove(&canvas, QPoint(100 - 30, 100));
        QCOMPARE(canvas.flipShownFrame(), 0);
        QTest::mouseRelease(&canvas, Qt::LeftButton, {}, QPoint(70, 100));
        QCOMPARE(doc.currentFrame(), 2);
        // No stroke was drawn while rolling.
        QCOMPARE(doc.undoStack()->count(), 0);
        canvas.stopFlip();
    }

    void markFiltersSelectDrawings()
    {
        Document doc;
        Layer *l = setup(doc, { "1", "2", "3", "4", "5", "6" });
        doc.setDrawingMark(l->uid, "1", DrawingMark::Key);
        doc.setDrawingMark(l->uid, "2", DrawingMark::InBetween);
        doc.setDrawingMark(l->uid, "3", DrawingMark::Breakdown);
        doc.setDrawingMark(l->uid, "4", DrawingMark::Key);
        doc.setDrawingMark(l->uid, "5", DrawingMark::InBetween);
        doc.setDrawingRetake(l->uid, "5", true);
        doc.setDrawingRetake(l->uid, "6", true); // Unmarked retake
        const int last = 5;
        QCOMPARE(drawingRunStarts(*l, 0, last, MarkFilter::Keys), (QVector<int> { 0, 3 }));
        QCOMPARE(drawingRunStarts(*l, 0, last, MarkFilter::KeysAndBreakdowns),
            (QVector<int> { 0, 2, 3 }));
        QCOMPARE(drawingRunStarts(*l, 0, last, MarkFilter::Breakdowns), (QVector<int> { 2 }));
        QCOMPARE(drawingRunStarts(*l, 0, last, MarkFilter::InBetweens), (QVector<int> { 1, 4 }));
        QCOMPARE(drawingRunStarts(*l, 0, last, MarkFilter::Retakes), (QVector<int> { 4, 5 }));
        QCOMPARE(drawingRunStarts(*l, 0, last, MarkFilter::All).size(), 6);
        // Neighbourhood flip of keys only keeps the current drawing.
        FlipSettings s;
        s.filter = MarkFilter::Keys;
        s.before = 2;
        s.after = 2;
        QCOMPARE(flipFrames(*l, 1, s), (QVector<int> { 0, 1, 3 }));
        // Keys for the non-drawing hand: K1, K2.
        QCOMPARE(keyDrawingFrame(*l, 1), 0);
        QCOMPARE(keyDrawingFrame(*l, 2), 3);
        QCOMPARE(keyDrawingFrame(*l, 3), -1);
    }

    void playbackFlipsOnlyMarkedDrawings()
    {
        Document doc;
        PlaybackController pb(&doc);
        Layer *l = setup(doc, { "1", "2", "3", "4", "5" });
        doc.setDrawingMark(l->uid, "1", DrawingMark::Key);
        doc.setDrawingMark(l->uid, "4", DrawingMark::Key);
        QCOMPARE(pb.filteredFrame(2), 2); // All
        pb.setMarkFilter(MarkFilter::Keys);
        QCOMPARE(pb.filteredFrame(0), 0);
        QCOMPARE(pb.filteredFrame(2), 0); // Holds key 1
        QCOMPARE(pb.filteredFrame(3), 3);
        QCOMPARE(pb.filteredFrame(4), 3);
        pb.setMarkFilter(MarkFilter::Retakes); // None marked: frame unchanged
        QCOMPARE(pb.filteredFrame(2), 2);
    }

    Layer *addCells(Document &doc, const QString &name, const QVector<std::pair<int, QString>> &runs)
    {
        Layer *b = doc.addLayer(LayerType::Drawing, name);
        for (const auto &r : runs) {
            Drawing d;
            d.name = r.second;
            doc.setDrawing(b->uid, d, QStringLiteral("d"));
            doc.exposeDrawing(b->uid, r.first, r.first, r.second);
        }
        return b;
    }

    void rippleShrinkAllLayersKeepsOtherExposures()
    {
        Document doc;
        Layer *a = setup(doc, { "1", "1", "1", "2" });
        Layer *b = addCells(doc, "B", { { 0, "x" }, { 2, "y" }, { 3, "y" } });
        doc.undoStack()->clear();
        const Uid ua = a->uid, ub = b->uid;
        // Shorten A's first cel from frames 0..2 to 0..0: B has a blank at 1 and "y" at 2.
        QVERIFY(doc.rippleCel(ua, 0, 0, true));
        QCOMPARE(doc.undoStack()->count(), 1);
        QCOMPARE(cellsOf(doc.scene().findLayer(ua), 4), (QStringList { "1", "2", "", "" }));
        // The blank is dropped, both "y" cells survive.
        QCOMPARE(cellsOf(doc.scene().findLayer(ub), 4), (QStringList { "x", "y", "y", "" }));
        doc.undoStack()->undo();
        QCOMPARE(cellsOf(doc.scene().findLayer(ub), 4), (QStringList { "x", "", "y", "y" }));
    }

    void rippleLengthenAllLayersDoesNotSplitHold()
    {
        Document doc;
        Layer *a = setup(doc, { "1", "2" });
        Layer *b = addCells(doc, "B", { { 0, "y" }, { 1, "y" }, { 2, "y" } });
        const Uid ua = a->uid, ub = b->uid;
        QVERIFY(doc.rippleCel(ua, 0, 1, true));
        QCOMPARE(cellsOf(doc.scene().findLayer(ua), 4), (QStringList { "1", "1", "2", "" }));
        QCOMPARE(cellsOf(doc.scene().findLayer(ub), 4), (QStringList { "y", "y", "y", "y" }));
    }

    void flipStopsOnFrameLayerAndDocumentChange()
    {
        Document doc;
        Layer *l = setup(doc, { "1", "2", "3", "4" });
        doc.addLayer(LayerType::Drawing, QStringLiteral("Other"));
        doc.setCurrentLayer(l->uid);
        doc.setCurrentFrame(1);
        CanvasView canvas(&doc);
        canvas.resize(400, 300);
        FlipSettings s;
        s.before = 1;
        s.after = 1;
        QVERIFY(canvas.startFlip(s));
        doc.setCurrentFrame(2);
        QVERIFY(!canvas.isFlipping());
        QVERIFY(canvas.startFlip(s));
        for (Layer *o : doc.scene().drawingLayers())
            if (o != l) {
                doc.setCurrentLayer(o->uid);
                break;
            }
        QVERIFY(!canvas.isFlipping());
        doc.setCurrentLayer(l->uid);
        QVERIFY(canvas.startFlip(s));
        doc.resetScene(std::make_unique<Scene>());
        QVERIFY(!canvas.isFlipping());
    }

    void filteredPlaybackKeepsPlayheadAndFlipsOnlyTheLayer()
    {
        Document doc;
        PlaybackController pb(&doc);
        Layer *l = setup(doc, { "1", "2", "3", "4", "5", "6" });
        doc.setDrawingMark(l->uid, "1", DrawingMark::Key);
        doc.setCurrentFrame(0);
        pb.setMarkFilter(MarkFilter::Keys);
        QSignalSpy spy(&pb, &PlaybackController::layerFrameOverride);
        pb.play();
        QTRY_VERIFY_WITH_TIMEOUT(doc.currentFrame() >= 2, 5000);
        pb.stop();
        // The playhead advanced for everything else; only the layer holds key 1.
        QVERIFY(doc.currentFrame() >= 2);
        bool sawOverride = false;
        for (const auto &args : spy)
            if (args.at(0).value<Uid>() == l->uid && args.at(1).toInt() == 0)
                sawOverride = true;
        QVERIFY(sawOverride);
        QCOMPARE(spy.last().at(0).value<Uid>(), Uid(0)); // Cleared on stop
        QCOMPARE(spy.last().at(1).toInt(), -1);

        // The canvas draws that layer at the override frame, the rest unchanged.
        Drawing d = *l->findDrawing("1");
        d.layer(ArtLayer::Line).strokes.push_back(
            lineStroke(doc.currentColor(), QPointF(-200, 0), QPointF(200, 0)));
        doc.setDrawing(l->uid, d, QStringLiteral("stroke"));
        CanvasView canvas(&doc);
        canvas.resize(300, 200);
        doc.setCurrentFrame(3);
        const QImage plain = canvas.renderDirect();
        canvas.setFrameOverride(l->uid, 0);
        const QImage overridden = canvas.renderDirect();
        QVERIFY(overridden != plain);
        QCOMPARE(doc.currentFrame(), 3);
        canvas.setFrameOverride(0, -1);
        QCOMPARE(canvas.renderDirect(), plain);
    }

    // ---- G115: retake marks -------------------------------------------------------
    void retakeKeepsMarkAndRoundTrips()
    {
        Document doc;
        Layer *l = setup(doc, { "1", "2" });
        doc.setDrawingMark(l->uid, "1", DrawingMark::Key);
        doc.undoStack()->clear();
        doc.setDrawingRetake(l->uid, "1", true);
        QCOMPARE(doc.undoStack()->count(), 1);
        doc.setDrawingRetake(l->uid, "1", true); // No change: no undo entry
        QCOMPARE(doc.undoStack()->count(), 1);
        doc.setDrawingRetake(l->uid, "1", true, 3);
        QCOMPARE(doc.undoStack()->count(), 2);
        const Drawing *d = doc.currentLayer()->findDrawing("1");
        QVERIFY(d->retake);
        QCOMPARE(d->retakeRound, 3);
        QCOMPARE(d->mark, DrawingMark::Key); // Original mark stays

        QTemporaryDir dir;
        const QString path = dir.filePath("retake.wpro");
        QString error;
        QVERIFY2(io::saveScene(doc.scene(), path, &error), qPrintable(error));
        std::unique_ptr<Scene> s = io::loadScene(path, &error);
        QVERIFY2(s, qPrintable(error));
        const Drawing *d1 = s->findLayer(l->uid)->findDrawing("1");
        const Drawing *d2 = s->findLayer(l->uid)->findDrawing("2");
        QVERIFY(d1->retake);
        QCOMPARE(d1->retakeRound, 3);
        QCOMPARE(d1->mark, DrawingMark::Key);
        QVERIFY(!d2->retake); // Optional on load: absent = not a retake
        QCOMPARE(d2->retakeRound, 0);

        doc.undoStack()->undo();
        QCOMPARE(doc.currentLayer()->findDrawing("1")->retakeRound, 1);
        doc.undoStack()->undo();
        QVERIFY(!doc.currentLayer()->findDrawing("1")->retake);
        doc.setDrawingRetake(l->uid, "1", false); // Clearing a non-retake: nothing
        QCOMPARE(doc.undoStack()->index(), 0);
    }

    // ---- G116: stepped keyframes --------------------------------------------------
    void steppedEvaluationValues()
    {
        AnimatedValue v(0);
        v.setKey(0, 0.0);
        v.setKey(10, 10.0);
        v.setInterpolation(0, Interpolation::Linear);
        QCOMPARE(v.valueAt(4.0), 4.0);
        v.setStep(3);
        QCOMPARE(v.valueAt(0.0), 0.0);
        QCOMPARE(v.valueAt(2.0), 0.0);
        QCOMPARE(v.valueAt(3.0), 3.0);
        QCOMPARE(v.valueAt(5.0), 3.0);
        QCOMPARE(v.valueAt(5.9), 3.0);
        QCOMPARE(v.valueAt(6.0), 6.0);
        QCOMPARE(v.valueAt(9.0), 9.0);
        QCOMPARE(v.valueAt(10.0), 10.0);
        v.setStep(2);
        QCOMPARE(v.valueAt(7.0), 6.0);
        QCOMPARE(v.valueAt(8.0), 8.0);
        v.setStep(1);
        QCOMPARE(v.valueAt(7.0), 7.0);
        // Steps count from the first key.
        AnimatedValue w(0);
        w.setKey(5, 0.0);
        w.setKey(15, 10.0);
        w.setInterpolation(5, Interpolation::Linear);
        w.setStep(4);
        QCOMPARE(w.valueAt(8.0), 0.0); // 5 + (3 / 4) * 4 = 5
        QCOMPARE(w.valueAt(9.0), 4.0); // step start 9
        QCOMPARE(w.valueAt(12.0), 4.0);
        QCOMPARE(w.valueAt(13.0), 8.0);
    }

    void steppedLayerTransformAndFile()
    {
        Document doc;
        Layer *l = setup(doc, { "1" });
        doc.modifyTransform(l->uid, QStringLiteral("keys"), [](LayerTransform &t) {
            t.channel(Channel::PosX).setKey(0, 0.0);
            t.channel(Channel::PosX).setKey(8, 80.0);
            t.channel(Channel::PosX).setInterpolation(0, Interpolation::Linear);
            t.setStep(2);
        });
        QCOMPARE(doc.currentLayer()->transform.step(), 2);
        const LayerTransform &t = doc.currentLayer()->transform;
        QCOMPARE(t.channel(Channel::PosX).valueAt(3), 20.0);
        QCOMPARE(t.channel(Channel::PosX).valueAt(4), 40.0);
        // The matrix follows the stepped value.
        QCOMPARE(t.matrixAt(3).dx(), t.matrixAt(2).dx());
        QVERIFY(t.matrixAt(4).dx() > t.matrixAt(3).dx());

        QTemporaryDir dir;
        const QString path = dir.filePath("step.wpro");
        QString error;
        QVERIFY2(io::saveScene(doc.scene(), path, &error), qPrintable(error));
        std::unique_ptr<Scene> s = io::loadScene(path, &error);
        QVERIFY2(s, qPrintable(error));
        const LayerTransform &lt = s->findLayer(l->uid)->transform;
        QCOMPARE(lt.step(), 2);
        QCOMPARE(lt.channel(Channel::PosX).valueAt(5), 40.0);
        QCOMPARE(lt.channel(Channel::PosY).step(), 2);

        doc.undoStack()->undo();
        QCOMPARE(doc.currentLayer()->transform.step(), 1);
    }

    // ---- G126: cell operations ----------------------------------------------------
    void cellOpsOnKnownExposure()
    {
        struct Case {
            CellOp op;
            int n;
            QStringList expect; // First 8 cells afterwards
        };
        const QStringList start = { "1", "2", "3", "4", "5", "6", "", "7" };
        const Case cases[] = {
            { CellOp::Reverse, 2, { "", "6", "5", "4", "3", "2", "1", "7" } },
            { CellOp::RollUp, 2, { "2", "3", "4", "5", "6", "", "1", "7" } },
            { CellOp::RollDown, 2, { "", "1", "2", "3", "4", "5", "6", "7" } },
            { CellOp::Each, 2, { "1", "3", "5", "", "7", "", "", "" } },
            { CellOp::Each, 3, { "1", "4", "", "7", "", "", "", "" } },
            { CellOp::Each, 4, { "1", "5", "7", "", "", "", "", "" } },
        };
        for (const Case &c : cases) {
            Document doc;
            Layer *l = setup(doc, start);
            const QVector<QString> before = l->exposure;
            QVERIFY(doc.applyCellOp({ l->uid }, 0, 6, c.op, { c.n, 1 }));
            QCOMPARE(cellsOf(doc.currentLayer(), 8), c.expect);
            QCOMPARE(doc.undoStack()->count(), 1);
            doc.undoStack()->undo();
            QCOMPARE(doc.currentLayer()->exposure, before);
            doc.undoStack()->redo();
            QCOMPARE(cellsOf(doc.currentLayer(), 8), c.expect);
        }
    }

    void autoexposeAndResetStep()
    {
        Document doc;
        Layer *l = setup(doc, { "1", "", "", "2", "", "3", "3", "" });
        QVERIFY(doc.applyCellOp({ l->uid }, 0, 7, CellOp::Autoexpose));
        QCOMPARE(cellsOf(doc.currentLayer(), 8),
            (QStringList { "1", "1", "1", "2", "2", "3", "3", "3" }));
        QVERIFY(doc.applyCellOp({ l->uid }, 0, 7, CellOp::ResetStep));
        QCOMPARE(cellsOf(doc.currentLayer(), 8),
            (QStringList { "1", "2", "3", "", "", "", "", "" }));
        QCOMPARE(doc.undoStack()->count(), 2);
        // Already on ones: nothing changes and nothing is recorded.
        QVERIFY(!doc.applyCellOp({ l->uid }, 0, 2, CellOp::ResetStep));
        QCOMPARE(doc.undoStack()->count(), 2);
        // Later cells follow a shortened range up.
        Document d2;
        Layer *l2 = setup(d2, { "1", "1", "2", "2", "9" });
        QVERIFY(d2.applyCellOp({ l2->uid }, 0, 3, CellOp::ResetStep));
        QCOMPARE(cellsOf(d2.currentLayer(), 5), (QStringList { "1", "2", "9", "", "" }));
    }

    void randomIsSeededAndReproducible()
    {
        const QVector<QString> in = { "1", "2", "3", "4", "5", "6", "7", "8" };
        const QVector<QString> a = applyCellOp(in, 0, 7, CellOp::Random, { 2, 42 });
        const QVector<QString> b = applyCellOp(in, 0, 7, CellOp::Random, { 2, 42 });
        QCOMPARE(a, b);
        QVector<QString> sorted = a;
        std::sort(sorted.begin(), sorted.end());
        QCOMPARE(sorted, in); // A permutation
        bool anyDifferent = false;
        for (quint32 seed = 1; seed < 8; ++seed)
            anyDifferent |= applyCellOp(in, 0, 7, CellOp::Random, { 2, seed }) != a;
        QVERIFY(anyDifferent);
        QVERIFY(a != in);
        // Only the range changes.
        const QVector<QString> part = applyCellOp(in, 2, 5, CellOp::Random, { 2, 7 });
        QCOMPARE(part.mid(0, 2), in.mid(0, 2));
        QCOMPARE(part.mid(6), in.mid(6));
    }

    void cellOpsOnSeveralLayersAreOneUndoStep()
    {
        Document doc;
        Layer *a = setup(doc, { "1", "2", "3" });
        Layer *b = doc.addLayer(LayerType::Drawing, QStringLiteral("B"));
        wptest::useVectorArt(doc);
        Drawing d;
        d.name = "x";
        doc.setDrawing(b->uid, d, QStringLiteral("d"));
        doc.exposeDrawing(b->uid, 0, 2, "x");
        doc.undoStack()->clear();
        const Uid ua = a->uid, ub = b->uid;
        QVERIFY(doc.applyCellOp({ ua, ub }, 0, 2, CellOp::Reverse));
        QCOMPARE(doc.undoStack()->count(), 1);
        QCOMPARE(cellsOf(doc.scene().findLayer(ua), 3), (QStringList { "3", "2", "1" }));
        doc.undoStack()->undo();
        QCOMPARE(cellsOf(doc.scene().findLayer(ua), 3), (QStringList { "1", "2", "3" }));
        QCOMPARE(cellsOf(doc.scene().findLayer(ub), 3), (QStringList { "x", "x", "x" }));
        // Layer b alone is unchanged by Reverse (all the same): not an extra entry.
        doc.undoStack()->clear();
        QVERIFY(!doc.applyCellOp({ ub }, 0, 2, CellOp::Reverse));
        QCOMPARE(doc.undoStack()->count(), 0);
    }

    void fillHandleExtendsPattern()
    {
        Document doc;
        Layer *l = setup(doc, { "1", "2", "3", "", "", "", "" });
        Drawing d;
        for (const char *n : { "4", "5" }) {
            d.name = n;
            doc.setDrawing(l->uid, d, QStringLiteral("d"));
        }
        doc.undoStack()->clear();
        QVERIFY(doc.fillCellPattern(l->uid, 0, 2, 4)); // 1 2 3 -> 4 5
        QCOMPARE(cellsOf(doc.currentLayer(), 7), (QStringList { "1", "2", "3", "4", "5", "", "" }));
        QCOMPARE(doc.undoStack()->count(), 1);
        QVERIFY(doc.fillCellPattern(l->uid, 0, 4, 8)); // 6 has no drawing: repeat the pattern
        QCOMPARE(cellsOf(doc.currentLayer(), 9),
            (QStringList { "1", "2", "3", "4", "5", "1", "2", "3", "4" }));
        QVERIFY(doc.fillCellPattern(l->uid, 0, 8, 5)); // Drag back: cells after 5 cleared
        QCOMPARE(cellsOf(doc.currentLayer(), 9),
            (QStringList { "1", "2", "3", "4", "5", "1", "", "", "" }));
        // Non-numeric pattern repeats.
        QVector<QString> r = fillCellPattern({ "a", "b", "", "", "", "" }, 0, 1, 5);
        QCOMPARE(r, (QVector<QString> { "a", "b", "a", "b", "a", "b" }));
    }

    // ---- G187: ripple timeline ----------------------------------------------------
    void rippleDragLengthensAndShortens()
    {
        Document doc;
        Layer *l = setup(doc, { "1", "1", "2", "3", "3", "" });
        const Uid uid = l->uid;
        // Drag the end of "1" from frame 1 to frame 3: two more frames, later cels shift by 2.
        QVERIFY(doc.rippleCel(uid, 1, 3));
        QCOMPARE(cellsOf(doc.currentLayer(), 8),
            (QStringList { "1", "1", "1", "1", "2", "3", "3", "" }));
        QCOMPARE(doc.undoStack()->count(), 1);
        // Shorten "3" (frames 5..6) to one frame: nothing after it, no shifting needed.
        QVERIFY(doc.rippleCel(uid, 5, 5));
        QCOMPARE(cellsOf(doc.currentLayer(), 8),
            (QStringList { "1", "1", "1", "1", "2", "3", "", "" }));
        // Shorten "1" back to two frames: later cels move up by 2.
        QVERIFY(doc.rippleCel(uid, 0, 1));
        QCOMPARE(cellsOf(doc.currentLayer(), 8),
            (QStringList { "1", "1", "2", "3", "", "", "", "" }));
        // Cannot drag the edge before the start of the cel (minimum one frame).
        QVERIFY(doc.rippleCel(uid, 0, -5));
        QCOMPARE(cellsOf(doc.currentLayer(), 4), (QStringList { "1", "2", "3", "" }));
        // No change, no undo entry.
        const int count = doc.undoStack()->count();
        QVERIFY(!doc.rippleCel(uid, 0, 0));
        QCOMPARE(doc.undoStack()->count(), count);
        for (int i = 0; i < count; ++i)
            doc.undoStack()->undo();
        QCOMPARE(cellsOf(doc.currentLayer(), 6), (QStringList { "1", "1", "2", "3", "3", "" }));
    }

    void rippleAllLayersShiftsEveryLayer()
    {
        Document doc;
        Layer *a = setup(doc, { "1", "1", "2", "2" });
        Layer *b = doc.addLayer(LayerType::Drawing, QStringLiteral("B"));
        wptest::useVectorArt(doc);
        Drawing d;
        d.name = "x";
        doc.setDrawing(b->uid, d, QStringLiteral("d"));
        d.name = "y";
        doc.setDrawing(b->uid, d, QStringLiteral("d"));
        doc.exposeDrawing(b->uid, 0, 0, "x");
        doc.exposeDrawing(b->uid, 2, 3, "y");
        doc.undoStack()->clear();
        const Uid ua = a->uid, ub = b->uid;
        QVERIFY(doc.rippleCel(ua, 0, 2, true));
        QCOMPARE(doc.undoStack()->count(), 1);
        QCOMPARE(cellsOf(doc.scene().findLayer(ua), 6),
            (QStringList { "1", "1", "1", "2", "2", "" }));
        QCOMPARE(cellsOf(doc.scene().findLayer(ub), 6),
            (QStringList { "x", "", "", "y", "y", "" }));
        doc.undoStack()->undo();
        QCOMPARE(cellsOf(doc.scene().findLayer(ub), 6), (QStringList { "x", "", "y", "y", "", "" }));
        QCOMPARE(cellsOf(doc.scene().findLayer(ua), 6), (QStringList { "1", "1", "2", "2", "", "" }));
    }

    void rippleGrowsSceneInsteadOfDroppingCells()
    {
        Document doc;
        setup(doc, {});
        const int frames = doc.scene().frameCount;
        Layer *l = doc.currentLayer();
        doc.exposeDrawing(l->uid, 0, 0, QString()); // no-op safety
        Drawing d;
        d.name = "1";
        doc.setDrawing(l->uid, d, QStringLiteral("d"));
        d.name = "2";
        doc.setDrawing(l->uid, d, QStringLiteral("d"));
        doc.exposeDrawing(l->uid, 0, 0, "1");
        doc.exposeDrawing(l->uid, frames - 1, frames - 1, "2");
        doc.undoStack()->clear();
        QVERIFY(doc.rippleCel(l->uid, 0, 2)); // two more frames: "2" would fall off the end
        QCOMPARE(doc.scene().frameCount, frames + 2);
        QCOMPARE(doc.currentLayer()->exposure.value(frames + 1), QStringLiteral("2"));
        QCOMPARE(doc.undoStack()->count(), 1);
        doc.undoStack()->undo();
        QCOMPARE(doc.scene().frameCount, frames);
        QCOMPARE(doc.currentLayer()->exposure.value(frames - 1), QStringLiteral("2"));
    }

    void newDrawingsCanInsteadOfOverwriting()
    {
        Document doc;
        Layer *l = setup(doc, { "1", "1", "2" });
        // Default: the new drawing overwrites the cell.
        QString n = doc.createDrawing(l->uid, 1);
        QCOMPARE(cellsOf(doc.currentLayer(), 4), (QStringList { "1", n, "2", "" }));
        doc.undoStack()->undo();
        QCOMPARE(cellsOf(doc.currentLayer(), 3), (QStringList { "1", "1", "2" }));
        ViewOptions v = doc.viewOptions();
        v.overwriteCells = false;
        doc.setViewOptions(v);
        const int index = doc.undoStack()->index();
        n = doc.createDrawing(l->uid, 1);
        QCOMPARE(cellsOf(doc.currentLayer(), 5), (QStringList { "1", n, "1", "2", "" }));
        QCOMPARE(doc.undoStack()->index(), index + 1); // One undo step
        doc.undoStack()->undo();
        QCOMPARE(cellsOf(doc.currentLayer(), 4), (QStringList { "1", "1", "2", "" }));
    }

    // ---- G128: version compare ----------------------------------------------------
    void compareRendersTheExpectedDifference()
    {
        Document doc;
        Layer *l = setup(doc, { "1", "2", "3" });
        const ColorId col = doc.currentColor();
        Drawing a = *l->findDrawing("1");
        a.layer(ArtLayer::Line).strokes.push_back(lineStroke(col, QPointF(-300, -100), QPointF(300, -100)));
        doc.setDrawing(l->uid, a, QStringLiteral("a"));
        Drawing b = *l->findDrawing("2");
        b.layer(ArtLayer::Line).strokes.push_back(lineStroke(col, QPointF(-300, 100), QPointF(300, 100)));
        doc.setDrawing(l->uid, b, QStringLiteral("b"));
        Drawing c = *l->findDrawing("3"); // Same as 1
        c.layer(ArtLayer::Line).strokes = a.layer(ArtLayer::Line).strokes;
        doc.setDrawing(l->uid, c, QStringLiteral("c"));
        const quint64 rev = doc.revision();
        const int undoCount = doc.undoStack()->count();

        const QSize size(480, 270);
        auto take = [&](const QString &name) {
            CompareTake t;
            t.scene = &doc.scene();
            t.layer = l->uid;
            t.drawing = name;
            return renderTake(t, size);
        };
        const QImage i1 = take("1"), i2 = take("2"), i3 = take("3");
        QCOMPARE(imageDifference(i1, i3).differing, 0);

        CompareOptions diff;
        diff.mode = CompareOptions::Mode::Difference;
        const QImage same = compareImages(i1, i3, diff);
        QCOMPARE(imageDifference(same, QImage(size, QImage::Format_ARGB32)).total, size.width() * size.height());
        for (int y = 0; y < same.height(); ++y)
            for (int x = 0; x < same.width(); ++x)
                QCOMPARE(same.pixel(x, y), qRgb(255, 255, 255));

        const QImage d12 = compareImages(i1, i2, diff);
        // Two bars 30 units thick on a 960x540 stage scaled by 0.5: each ~ 600*0.5 x 15 px.
        int dark = 0;
        for (int y = 0; y < d12.height(); ++y)
            for (int x = 0; x < d12.width(); ++x)
                if (qGray(d12.pixel(x, y)) < 128)
                    ++dark;
        const DifferenceStats stats = imageDifference(i1, i2);
        // Two bars, each 600 x 30 stage units, scaled to the 480 px wide picture.
        const double sc = size.width() / doc.scene().cameraRect().width();
        const double expected = 2 * (600 * sc) * (30 * sc);
        QVERIFY2(stats.differing > expected * 0.8 && stats.differing < expected * 1.5,
            qPrintable(QStringLiteral("%1 vs %2").arg(stats.differing).arg(expected)));
        QVERIFY(dark > 0);
        // The bar of drawing 1 is above the middle, that of drawing 2 below.
        QCOMPARE(qGray(d12.pixel(size.width() / 2, size.height() / 2 - 25)) < 200, true);
        QCOMPARE(qGray(d12.pixel(size.width() / 2, size.height() / 2 + 25)) < 200, true);
        QCOMPARE(qGray(d12.pixel(size.width() / 2, size.height() / 2)), 255);

        // Overlay: A red above, B green below; opacity 0 shows only A.
        CompareOptions ov;
        ov.opacity = 0.5;
        const QImage o = compareImages(i1, i2, ov);
        const QRgb top = o.pixel(size.width() / 2, size.height() / 2 - 25);
        const QRgb bottom = o.pixel(size.width() / 2, size.height() / 2 + 25);
        QVERIFY(qRed(top) > qGreen(top) + 40);
        QVERIFY(qGreen(bottom) > qRed(bottom) + 40);
        ov.opacity = 0.0;
        const QImage onlyA = compareImages(i1, i2, ov);
        QCOMPARE(qRgb(255, 255, 255), onlyA.pixel(size.width() / 2, size.height() / 2 + 25));
        // Side by side is twice the width (plus the gap).
        CompareOptions sbs;
        sbs.mode = CompareOptions::Mode::SideBySide;
        QCOMPARE(compareImages(i1, i2, sbs).width(), size.width() * 2 + 4);

        // Nothing was modified.
        QCOMPARE(doc.revision(), rev);
        QCOMPARE(doc.undoStack()->count(), undoCount);
    }

    void compareWithAnotherProjectFile()
    {
        Document a;
        Layer *la = setup(a, { "1" });
        Drawing d = *la->findDrawing("1");
        d.layer(ArtLayer::Line).strokes.push_back(
            lineStroke(a.currentColor(), QPointF(-300, 0), QPointF(300, 0)));
        a.setDrawing(la->uid, d, QStringLiteral("s"));

        QTemporaryDir dir;
        const QString path = dir.filePath("other.wpro");
        QString error;
        QVERIFY2(io::saveScene(a.scene(), path, &error), qPrintable(error));
        // The "current" project moves the line.
        d.layer(ArtLayer::Line).strokes[0].points[0].pos = QPointF(-300, 150);
        d.layer(ArtLayer::Line).strokes[0].points[1].pos = QPointF(300, 150);
        a.setDrawing(la->uid, d, QStringLiteral("move"));
        std::unique_ptr<Scene> other = io::loadScene(path, &error);
        QVERIFY2(other, qPrintable(error));
        const quint64 rev = a.revision();

        CompareTake ta, tb;
        ta.scene = &a.scene();
        tb.scene = other.get();
        const QSize size(320, 180);
        const QImage ia = renderTake(ta, size), ib = renderTake(tb, size);
        QVERIFY(imageDifference(ia, ib).ratio() > 0.01);
        QCOMPARE(imageDifference(ib, renderTake(tb, size)).differing, 0);
        QCOMPARE(a.revision(), rev);
    }
};

QTEST_MAIN(TestTimelineCsp)
#include "tst_timeline_csp.moc"
