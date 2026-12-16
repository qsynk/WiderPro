#include "TestSupport.h"
#include "core/Document.h"
#include "panels/onion/OnionSkinPanel.h"
#include "render/Renderer.h"
#include "tools/annotate/AnnotateTool.h"
#include "tools/annotate/NoteArt.h"
#include "tools/drawing/EraseOps.h"
#include "tools/drawing/EraserTool.h"
#include "tools/drawing/PencilTool.h"
#include "tools/drawing/TraceLines.h"
#include "tools/inkpaint/PaintTool.h"
#include "tools/layout/LayoutTemplate.h"
#include "tools/select/SelectTool.h"
#include "tools/shapes/ShapeTool.h"

#include <QPainter>
#include <QTest>

#include <cmath>

using namespace wp;

namespace {

ToolEvent ev(double x, double y)
{
    ToolEvent e;
    e.stagePos = e.viewPos = QPointF(x, y);
    return e;
}

void drag(Tool &t, QPointF a, QPointF b)
{
    t.press(ev(a.x(), a.y()));
    t.move(ev((a.x() + b.x()) / 2, (a.y() + b.y()) / 2));
    t.move(ev(b.x(), b.y()));
    t.release(ev(b.x(), b.y()));
}

VectorStroke line(ColorId c, QPointF a, QPointF b, double width = 4)
{
    return noteart::makeStroke({ a, b }, c, width, false);
}

VectorStroke rect(ColorId c, const QRectF &r, double width = 3)
{
    VectorStroke s = noteart::makeStroke(
        { r.topLeft(), r.topRight(), r.bottomRight(), r.bottomLeft(), r.topLeft() }, c, width,
        false);
    s.closed = true;
    return s;
}

} // namespace

class TestLinePaint : public QObject {
    Q_OBJECT

private:
    Document *doc = nullptr;
    ColorId black = 0, red = 0, blue = 0;

    template <class T> void ctx(T &tool) { tool.setContext(doc, nullptr, nullptr); }
    Layer *layer() { return doc->currentLayer(); }
    Drawing *drawing() { return doc->currentDrawing(); }
    int count() { return doc->undoStack()->count(); }

    // Adds strokes/fills to the current drawing's art layer as one undo step.
    void add(ArtLayer a, const QVector<VectorStroke> &strokes, const QVector<FillRegion> &fills = {})
    {
        Drawing *d = doc->editableDrawing();
        QVERIFY(d);
        const Drawing before = *d;
        for (const VectorStroke &s : strokes)
            d->layer(a).strokes.push_back(s);
        for (const FillRegion &f : fills)
            d->layer(a).fills.push_back(f);
        doc->commitDrawing(doc->currentLayerUid(), d->name, before, QStringLiteral("test"));
    }
    FillRegion fillRect(ColorId c, const QRectF &r)
    {
        FillRegion f;
        f.uid = newUid();
        f.color = c;
        f.path.addRect(r);
        return f;
    }
    // Direct (non-undoable) drawing used by render tests.
    void putDrawing(const QString &name, int frame, const QVector<VectorStroke> &strokes)
    {
        Drawing d;
        d.name = name;
        d.layer(ArtLayer::Line).strokes = strokes;
        Layer *l = layer();
        l->drawings[name] = d;
        l->resizeExposure(doc->scene().frameCount);
        l->exposure[frame] = name;
    }
    static QColor pixelAt(const QImage &img, int x, int y) { return img.pixelColor(x, y); }

private slots:
    void init()
    {
        delete doc;
        doc = new Document;
        wptest::useVectorArt(*doc);
        const auto &sw = doc->scene().palettes.palettes[0].swatches;
        black = sw[0].id;
        red = sw[5].id;
        blue = sw[10].id;
        doc->setCurrentColor(black);
        PaintTool::settings() = PaintSettings();
        PaintTool::settings().gapIndex = 0;
        ShapeTool::settings() = ShapeSettings();
    }
    void cleanup()
    {
        delete doc;
        doc = nullptr;
    }

    // ---- 1. Selective eraser ---------------------------------------------------
    void selectiveEraseKeepsOtherColours()
    {
        add(ArtLayer::Line,
            { line(red, { -50, 0 }, { 50, 0 }), line(blue, { -50, 10 }, { 50, 10 }),
                line(black, { -50, 20 }, { 50, 20 }) });
        doc->setCurrentColor(red);
        EraserTool eraser;
        ctx(eraser);
        eraser.settings().eraseOnly = eraseops::Filter::CurrentColour;
        eraser.settings().size = 80;
        eraser.settings().pressureSize = false;
        drag(eraser, { -60, 10 }, { 60, 10 });
        const auto &strokes = drawing()->layer(ArtLayer::Line).strokes;
        QCOMPARE(strokes.size(), 2);
        for (const VectorStroke &s : strokes)
            QVERIFY(s.color != red);
        doc->undoStack()->undo();
        QCOMPARE(drawing()->layer(ArtLayer::Line).strokes.size(), 3);
        doc->undoStack()->redo();
        QCOMPARE(drawing()->layer(ArtLayer::Line).strokes.size(), 2);
    }
    void eraseLinesOnlyAndAreasOnly()
    {
        add(ArtLayer::Colour, { line(black, { -50, 0 }, { 50, 0 }) },
            { fillRect(red, QRectF(-40, -40, 80, 80)) });
        doc->setCurrentArtLayer(ArtLayer::Colour);
        EraserTool eraser;
        ctx(eraser);
        eraser.settings().size = 200;
        eraser.settings().pressureSize = false;
        eraser.settings().eraseOnly = eraseops::Filter::LinesOnly;
        drag(eraser, { -60, 0 }, { 60, 0 });
        QCOMPARE(drawing()->layer(ArtLayer::Colour).strokes.size(), 0);
        QCOMPARE(drawing()->layer(ArtLayer::Colour).fills.size(), 1);
        add(ArtLayer::Colour, { line(black, { -50, 0 }, { 50, 0 }) });
        eraser.settings().eraseOnly = eraseops::Filter::AreasOnly;
        drag(eraser, { -60, 0 }, { 60, 0 });
        QCOMPARE(drawing()->layer(ArtLayer::Colour).strokes.size(), 1);
        QVERIFY(drawing()->layer(ArtLayer::Colour).fills.isEmpty());
    }
    void selectiveEraseBitmapUsesTolerance()
    {
        layer()->artMode[size_t(int(ArtLayer::Line))] = ArtMode::Bitmap;
        Drawing *d = doc->editableDrawing();
        QVERIFY(d);
        BitmapCanvas &bm = d->layer(ArtLayer::Line).bitmap;
        bm.ensureCovers(QRectF(-50, -50, 100, 100));
        const QColor c = doc->scene().palettes.colorOf(red);
        const QColor other = doc->scene().palettes.colorOf(blue);
        bm.image.fill(Qt::transparent);
        for (int y = 0; y < bm.image.height(); ++y)
            for (int x = 0; x < bm.image.width(); ++x)
                bm.image.setPixelColor(x, y, x < bm.image.width() / 2 ? c : other);
        doc->setCurrentColor(red);
        eraseops::Filter f;
        f.only = eraseops::Filter::CurrentColour;
        f.colour = c;
        f.tolerance = 10;
        QPainterPath all;
        all.addRect(bm.bounds());
        QVERIFY(eraseops::eraseBitmapArea(bm, all, f));
        QCOMPARE(bm.image.pixelColor(2, 5).alpha(), 0);
        QVERIFY(bm.image.pixelColor(bm.image.width() - 3, 5).alpha() > 200);
        // Soft dab with the same filter leaves the other colour alone too.
        QVERIFY(!eraseops::eraseBitmapDab(bm, bm.toLocal(QPointF(bm.image.width() - 5, 5)), 3, 0.5, f));
    }
    void lassoEraseOnlyInsideLasso()
    {
        add(ArtLayer::Line, { line(black, { -100, 0 }, { 100, 0 }) });
        EraserTool eraser;
        ctx(eraser);
        eraser.settings().eraseMode = EraserTool::Lasso;
        eraser.settings().pressureSize = false;
        QVERIFY(eraser.eraseLasso({ { -20, -20 }, { 20, -20 }, { 20, 20 }, { -20, 20 } }));
        const auto &strokes = drawing()->layer(ArtLayer::Line).strokes;
        QCOMPARE(strokes.size(), 2); // Split around the lasso
    }
    void segmentEraseRemovesOneSegment()
    {
        add(ArtLayer::Line,
            { line(black, { 0, 0 }, { 300, 0 }), line(black, { 100, -50 }, { 100, 50 }),
                line(black, { 200, -50 }, { 200, 50 }) });
        EraserTool eraser;
        ctx(eraser);
        eraser.settings().eraseMode = EraserTool::Segment;
        QVERIFY(eraser.eraseSegmentAt({ 150, 1 }));
        const auto &strokes = drawing()->layer(ArtLayer::Line).strokes;
        QCOMPARE(strokes.size(), 4); // Left and right pieces + two verticals
        int horizontals = 0;
        for (const VectorStroke &s : strokes) {
            if (std::abs(s.points.first().pos.y() - s.points.last().pos.y()) < 1e-6) {
                ++horizontals;
                const double a = s.points.first().pos.x(), b = s.points.last().pos.x();
                QVERIFY(std::max(a, b) <= 100.5 || std::min(a, b) >= 199.5);
            }
        }
        QCOMPARE(horizontals, 2);
        // Clicking an end segment removes only that piece.
        QVERIFY(eraser.eraseSegmentAt({ 20, 0 }));
        QCOMPARE(drawing()->layer(ArtLayer::Line).strokes.size(), 3);
        doc->undoStack()->undo();
        QCOMPARE(drawing()->layer(ArtLayer::Line).strokes.size(), 4);
        // A click far from any line does nothing.
        QVERIFY(!eraser.eraseSegmentAt({ 150, 200 }));
    }
    void segmentEraseOnClosedShape()
    {
        add(ArtLayer::Line,
            { rect(black, QRectF(0, 0, 200, 100)), line(black, { 100, -20 }, { 100, 120 }) });
        EraserTool eraser;
        ctx(eraser);
        QVERIFY(eraser.eraseSegmentAt({ 50, 0 })); // Top-left half of the top edge
        // The rectangle is now open; the vertical bar remains.
        const auto &strokes = drawing()->layer(ArtLayer::Line).strokes;
        QVERIFY(strokes.size() >= 2);
        for (const VectorStroke &s : strokes)
            QVERIFY(!s.closed);
    }

    // ---- 2. Colour trace lines ----------------------------------------------------
    void traceLineGoesToColourTraceSubLayer()
    {
        PencilTool pencil;
        ctx(pencil);
        pencil.settings().traceLine = 1;
        pencil.settings().lineBuilding = false;
        drag(pencil, { 0, 0 }, { 100, 0 });
        Layer *l = layer();
        const SubLayerDef *trace = nullptr;
        for (const SubLayerDef &d : l->subLayers)
            if (d.role == SubLayerDef::Role::ColourTrace)
                trace = &d;
        QVERIFY(trace);
        QCOMPARE(trace->anchor, ArtLayer::Colour);
        QCOMPARE(doc->currentSubLayer(), trace->uid);
        const tracelines::Colours cols = tracelines::ensureSwatches(doc);
        QVERIFY(cols.red && cols.blue && cols.green);
        QVERIFY(cols.red != cols.blue && cols.blue != cols.green);
        const Drawing *d = drawing();
        QVERIFY(d);
        QCOMPARE(d->subArt.at(trace->uid).strokes.size(), 1);
        QCOMPARE(d->subArt.at(trace->uid).strokes[0].color, cols.red);
        QVERIFY(d->layer(ArtLayer::Line).strokes.isEmpty());
        // Blue shadow line goes to the same sub-layer.
        pencil.settings().traceLine = 2;
        drag(pencil, { 0, 20 }, { 100, 20 });
        QCOMPARE(drawing()->subArt.at(trace->uid).strokes.size(), 2);
        QCOMPARE(drawing()->subArt.at(trace->uid).strokes[1].color, cols.blue);
        // Swatches are not duplicated.
        int named = 0;
        for (const Swatch &s : doc->scene().palettes.palettes[0].swatches)
            if (s.name.startsWith(QStringLiteral("Trace ")))
                ++named;
        QCOMPARE(named, 3);
        // Switching trace off returns to the art layer.
        pencil.setTraceLine(0);
        QCOMPARE(doc->currentSubLayer(), Uid(0));
        drag(pencil, { 0, 40 }, { 100, 40 });
        QCOMPARE(drawing()->layer(ArtLayer::Line).strokes.size(), 1);
        QCOMPARE(drawing()->layer(ArtLayer::Line).strokes[0].color, black);
    }
    void convertTraceLinesCreatesInvisibleBoundaries()
    {
        add(ArtLayer::Line, { rect(black, QRectF(0, 0, 200, 200)) });
        PencilTool pencil;
        ctx(pencil);
        pencil.settings().traceLine = 2;
        pencil.settings().lineBuilding = false;
        pencil.settings().stabilizerMode = 0;
        pencil.settings().smoothing = 0;
        drag(pencil, { 100, -10 }, { 100, 210 });
        const int before = count();
        tracelines::ConvertOptions opts;
        opts.hideTraceLayer = true;
        const int n = tracelines::convertTraceLines(doc, doc->currentLayerUid(), opts);
        QCOMPARE(n, 1);
        const auto &colour = drawing()->layer(ArtLayer::Colour).strokes;
        QCOMPARE(colour.size(), 1);
        QCOMPARE(colour[0].type, StrokeType::Invisible);
        // The trace layer is hidden, and converting again adds nothing.
        bool visible = true;
        for (const SubLayerDef &d : layer()->subLayers)
            if (d.role == SubLayerDef::Role::ColourTrace)
                visible = d.visible;
        QVERIFY(!visible);
        QCOMPARE(tracelines::convertTraceLines(doc, doc->currentLayerUid(), opts), 0);
        // One undo step restores everything.
        doc->undoStack()->undo();
        QVERIFY(drawing()->layer(ArtLayer::Colour).strokes.isEmpty());
        QCOMPARE(count() - 1, before);
        doc->undoStack()->redo();
        QCOMPARE(drawing()->layer(ArtLayer::Colour).strokes.size(), 1);

        // The paint tool now fills only one half of the rectangle.
        doc->setCurrentArtLayer(ArtLayer::Line);
        doc->setCurrentSubLayer(0);
        doc->setCurrentColor(red);
        PaintToolPaint paint;
        ctx(paint);
        QVERIFY(paint.applyAt({ 50, 100 }));
        const auto &fills = drawing()->layer(ArtLayer::Colour).fills;
        QCOMPARE(fills.size(), 1);
        QVERIFY(fills[0].path.boundingRect().width() < 120);
        QVERIFY(fills[0].path.boundingRect().width() > 80);
        QVERIFY(paint.applyAt({ 150, 100 }));
        QCOMPARE(drawing()->layer(ArtLayer::Colour).fills.size(), 2);
    }
    void convertTraceLinesAllDrawings()
    {
        PencilTool pencil;
        ctx(pencil);
        pencil.settings().traceLine = 1;
        pencil.settings().lineBuilding = false;
        drag(pencil, { 0, 0 }, { 50, 0 });
        doc->setCurrentFrame(1);
        drag(pencil, { 0, 10 }, { 50, 10 });
        doc->setCurrentFrame(0);
        QVERIFY(layer()->drawingNames().size() >= 2);
        tracelines::ConvertOptions opts;
        opts.allDrawings = true;
        QCOMPARE(tracelines::convertTraceLines(doc, doc->currentLayerUid(), opts), 2);
        QCOMPARE(layer()->findDrawing(layer()->drawingNames()[0])->layer(ArtLayer::Colour).strokes.size(), 1);
        QCOMPARE(layer()->findDrawing(layer()->drawingNames()[1])->layer(ArtLayer::Colour).strokes.size(), 1);
    }

    // ---- 3. Annotation ---------------------------------------------------------------
    void annotationsGoToNotesSubLayerAndNeverRender()
    {
        const QImage blank = Renderer::renderFrame(doc->scene(), 0);
        AnnotateTool tool;
        ctx(tool);
        QVERIFY(tool.addArrow({ -200, 0 }, { 200, 0 }));
        QVERIFY(tool.addSpacingChart({ -200, 50 }, { 200, 50 }));
        QVector<QPointF> arc;
        for (int i = 0; i <= 20; ++i)
            arc.push_back({ -150.0 + i * 15, -100 - 60 * std::sin(i / 20.0 * 3.14159) });
        QVERIFY(tool.addArc(arc));
        QVERIFY(tool.addFreehand({ { 0, 100 }, { 30, 120 }, { 60, 100 }, { 90, 130 } }));
        QVERIFY(tool.addText({ -100, 150 }, QStringLiteral("HOLD")));
        const SubLayerDef *notes = nullptr;
        for (const SubLayerDef &d : layer()->subLayers)
            if (d.role == SubLayerDef::Role::Notes)
                notes = &d;
        QVERIFY(notes);
        QCOMPARE(notes->anchor, ArtLayer::Overlay);
        const ArtContent &art = drawing()->subArt.at(notes->uid);
        QVERIFY(art.strokes.size() > 8); // arrow(2) + chart(1+5) + arc(2) + freehand
        QVERIFY(drawing()->isEmpty() || drawing()->layer(ArtLayer::Overlay).strokes.isEmpty());
        // Exports and renders leave the notes out ...
        QCOMPARE(Renderer::renderFrame(doc->scene(), 0), blank);
        // ... while the canvas draws them.
        QImage view(480, 360, QImage::Format_ARGB32_Premultiplied);
        view.fill(Qt::white);
        {
            QPainter p(&view);
            p.translate(240, 180);
            Renderer::Options o;
            o.drawBackground = false;
            Renderer::drawStage(p, doc->scene(), 0, o);
        }
        QImage empty(480, 360, QImage::Format_ARGB32_Premultiplied);
        empty.fill(Qt::white);
        QVERIFY(view != empty);
        // The pen is the red note colour, undo removes a note.
        QCOMPARE(doc->scene().palettes.colorOf(art.strokes[0].color), QColor(0xe8, 0x2f, 0x2f));
        const int n = art.fills.size();
        doc->undoStack()->undo();
        QVERIFY(drawing()->subArt.at(notes->uid).fills.size() < n);
    }
    void spacingChartPositions()
    {
        const QVector<double> lin = noteart::spacingPositions(3, 0);
        QCOMPARE(lin.size(), 5);
        QCOMPARE(lin.first(), 0.0);
        QCOMPARE(lin.last(), 1.0);
        QVERIFY(std::abs(lin[2] - 0.5) < 1e-9);
        const QVector<double> slowIn = noteart::spacingPositions(3, 1);
        QVERIFY(slowIn[1] < lin[1]);
        const QVector<double> slowOut = noteart::spacingPositions(3, 2);
        QVERIFY(slowOut[1] > lin[1]);
        const QVector<double> both = noteart::spacingPositions(3, 3);
        QVERIFY(both[1] < lin[1] && both[3] > lin[3]);
    }
    void annotateOnLockedLayerDoesNothing()
    {
        doc->editableDrawing();
        doc->modifyLayer(doc->currentLayerUid(), QStringLiteral("lock"), [](Layer &l) { l.locked = true; });
        AnnotateTool tool;
        ctx(tool);
        QVERIFY(!tool.addArrow({ 0, 0 }, { 50, 0 }));
        QVERIFY(layer()->subLayers.isEmpty());
    }

    // ---- 4. Onion skins -----------------------------------------------------------------
    QImage renderOnion(const OnionSkinSettings &s, int frame)
    {
        QImage img(400, 300, QImage::Format_ARGB32_Premultiplied);
        img.fill(Qt::white);
        QPainter p(&img);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.translate(200, 150);
        Renderer::drawOnionSkins(p, doc->scene(), *layer(), frame, s);
        return img;
    }
    void setupThreeDrawings()
    {
        putDrawing(QStringLiteral("1"), 0, { line(black, { -100, -40 }, { -100, 40 }, 30) });
        putDrawing(QStringLiteral("2"), 1, { line(black, { 0, -40 }, { 0, 40 }, 30) });
        putDrawing(QStringLiteral("3"), 2, { line(black, { 100, -40 }, { 100, 40 }, 30) });
    }
    void keyColourOnionSkinsAreDistinct()
    {
        setupThreeDrawings();
        OnionSkinSettings s;
        s.enabled = true;
        s.previous = 1;
        s.next = 1;
        s.opacity = 1.0;
        s.mode = OnionSkinSettings::Mode::KeyColours;
        const QImage img = renderOnion(s, 1);
        const QColor prev = pixelAt(img, 100, 150);
        const QColor next = pixelAt(img, 300, 150);
        QVERIFY(prev != next);
        QCOMPARE(prev.red(), OnionSkinSettings::keyColour(0).red());
        QCOMPARE(prev.green(), OnionSkinSettings::keyColour(0).green());
        QCOMPARE(next.red(), OnionSkinSettings::keyColour(2).red());
        QCOMPARE(next.green(), OnionSkinSettings::keyColour(2).green());
        // The default Wash mode uses only two colours: previous red / next green.
        s.mode = OnionSkinSettings::Mode::Wash;
        const QImage wash = renderOnion(s, 1);
        QCOMPARE(pixelAt(wash, 100, 150).red(), s.previousColor.red());
        QCOMPARE(pixelAt(wash, 300, 150).green(), s.nextColor.green());
        // Six distinct palette colours.
        QSet<QRgb> colours;
        for (int i = 0; i < OnionSkinSettings::kKeyColourCount; ++i)
            colours.insert(OnionSkinSettings::keyColour(i).rgb());
        QCOMPARE(colours.size(), 6);
    }
    void keyColoursFollowTheDrawingNotThePosition()
    {
        setupThreeDrawings();
        OnionSkinSettings s;
        s.enabled = true;
        s.previous = 2;
        s.next = 0;
        s.opacity = 1.0;
        s.previousOpacities = { 1.0, 1.0 };
        s.mode = OnionSkinSettings::Mode::KeyColours;
        // At frame 2 the skin of drawing "1" (x = -100) keeps its colour, index 0.
        const QImage img = renderOnion(s, 2);
        QCOMPARE(pixelAt(img, 100, 150).red(), OnionSkinSettings::keyColour(0).red());
        QCOMPARE(pixelAt(img, 200, 150).red(), OnionSkinSettings::keyColour(1).red());
    }
    void perOffsetOpacityBars()
    {
        setupThreeDrawings();
        OnionSkinSettings s;
        s.enabled = true;
        s.previous = 1;
        s.next = 1;
        s.opacity = 1.0;
        s.mode = OnionSkinSettings::Mode::Wash;
        const int fullGreen = pixelAt(renderOnion(s, 1), 100, 150).green();
        s.previousOpacities = { 0.25 };
        const QImage img = renderOnion(s, 1);
        const int dimmed = pixelAt(img, 100, 150).green();
        QVERIFY2(dimmed > fullGreen + 100, qPrintable(QString::number(dimmed)));
        // The next skin has no entry: automatic opacity.
        QCOMPARE(pixelAt(img, 300, 150), pixelAt(renderOnion(OnionSkinSettings(s), 1), 300, 150));
        QCOMPARE(pixelAt(img, 300, 150).green(), s.nextColor.green());
        // Zero hides the skin.
        s.previousOpacities = { 0.0 };
        QCOMPARE(pixelAt(renderOnion(s, 1), 100, 150), QColor(Qt::white));
    }
    void offsetBarHelpers()
    {
        OnionSkinSettings s;
        s.previous = 3;
        s.next = 2;
        s.opacity = 0.6;
        QVERIFY(std::abs(OnionOffsetBars::effectiveOpacity(s, -1) - 0.6) < 1e-9);
        const double auto3 = OnionOffsetBars::effectiveOpacity(s, -3);
        OnionOffsetBars::setOffsetOpacity(s, -2, 0.9);
        QCOMPARE(s.previousOpacities.size(), 3); // Filled up to the farthest skin
        QCOMPARE(s.previousOpacities[1], 0.9);
        QVERIFY(std::abs(s.previousOpacities[2] - auto3) < 1e-9); // Automatic fade is kept
        QVERIFY(s.nextOpacities.isEmpty());
        OnionOffsetBars::setOffsetOpacity(s, 1, 0.1);
        QCOMPARE(s.nextOpacities[0], 0.1);
        OnionOffsetBars::setOffsetOpacity(s, 0, 0.5); // The current drawing is not editable
        QCOMPARE(OnionOffsetBars::effectiveOpacity(s, 0), 1.0);
    }
    void onionNotesAreHidden()
    {
        setupThreeDrawings();
        AnnotateTool tool;
        ctx(tool);
        doc->setCurrentFrame(0);
        QVERIFY(tool.addArrow({ -150, 100 }, { -50, 100 }));
        OnionSkinSettings s;
        s.enabled = true;
        s.previous = 0;
        s.next = 0;
        s.previous = 1;
        const QImage img = renderOnion(s, 1);
        // The arrow lies at y = +100 (image y 250) and must not show in the skin.
        QCOMPARE(pixelAt(img, 100, 250), QColor(Qt::white));
        QVERIFY(pixelAt(img, 100, 150) != QColor(Qt::white));
    }

    // ---- 5. Layout template -----------------------------------------------------------------
    void layoutTemplateLayer()
    {
        CutInfo cut;
        cut.title = QStringLiteral("My Show");
        cut.episode = QStringLiteral("12");
        cut.scene = QStringLiteral("5");
        cut.cut = QStringLiteral("068");
        cut.part = QStringLiteral("A");
        doc->setCutInfo(cut);
        const Uid current = doc->currentLayerUid();
        const int layersBefore = int(doc->scene().root->children.size());
        const int undoBefore = count();
        const Uid uid = layout::createTemplateLayer(doc);
        QVERIFY(uid);
        Layer *lo = doc->scene().findLayer(uid);
        QVERIFY(lo);
        QCOMPARE(lo->name, layout::templateLayerName());
        QVERIFY(lo->locked);
        QCOMPARE(int(doc->scene().root->children.size()), layersBefore + 1);
        QCOMPARE(doc->scene().root->children.back().get(), lo); // Bottom of the stack
        QCOMPARE(doc->currentLayerUid(), current); // The user's layer stays current
        QCOMPARE(lo->subLayers.size(), 1);
        QCOMPARE(lo->subLayers[0].role, SubLayerDef::Role::Notes);
        QCOMPARE(lo->exposure.size(), doc->scene().frameCount);
        for (const QString &cell : lo->exposure)
            QCOMPARE(cell, lo->exposure[0]);
        QVERIFY(!lo->exposure[0].isEmpty());
        const Drawing *d = lo->findDrawing(lo->exposure[0]);
        QVERIFY(d);
        const ArtContent &art = d->subArt.at(lo->subLayers[0].uid);
        // Paper, 110 frame, standard frame, 4+4 marks and 5 header boxes.
        QVERIFY(art.strokes.size() >= 3 + 2 + 4 + 5);
        QVERIFY(art.fills.size() >= 5 + 3); // Labels + values + frame captions
        // The standard frame is the camera rectangle.
        const QRectF cam = doc->scene().cameraRect();
        bool found = false;
        for (const VectorStroke &s : art.strokes) {
            if (s.closed && s.points.size() == 5
                && QRectF(s.points[0].pos, s.points[2].pos).normalized() == cam)
                found = true;
        }
        QVERIFY(found);
        // Header text carries the cut information and the length.
        const QRectF paperBounds = art.bounds();
        QVERIFY(paperBounds.contains(cam));
        QCOMPARE(layout::buildTemplateArt(doc->scene()).strokes.size(), art.strokes.size());
        // One undo step removes it all; running again reuses the layer.
        QVERIFY(count() > undoBefore);
        doc->undoStack()->undo();
        QVERIFY(!doc->scene().findLayer(uid));
        doc->undoStack()->redo();
        const Uid again = layout::createTemplateLayer(doc);
        QCOMPARE(again, uid);
        QCOMPARE(int(doc->scene().root->children.size()), layersBefore + 1);
    }
    void layoutTemplateIsNotRendered()
    {
        const QImage blank = Renderer::renderFrame(doc->scene(), 0);
        QVERIFY(layout::createTemplateLayer(doc));
        QCOMPARE(Renderer::renderFrame(doc->scene(), 0), blank);
    }
    void layoutTimeBoxFromSceneLength()
    {
        // 48 frames at 24 fps = "2+0"; the TIME value is a text fill, so a longer scene changes it.
        const ArtContent a = layout::buildTemplateArt(doc->scene());
        doc->setSceneSettings(1920, 1080, 24, 100, Qt::white);
        const ArtContent b = layout::buildTemplateArt(doc->scene());
        QCOMPARE(a.strokes.size(), b.strokes.size());
        QCOMPARE(secondsPlusFrames(100, 24), QStringLiteral("4+4"));
    }

    // ---- 5b. Camera from frame rectangles ------------------------------------------------------
    void cameraFramesFromRectangles()
    {
        const QRectF a(-960, -540, 1920, 1080); // Full frame
        const QRectF b(0, -200, 960, 540); // Zoomed pan to the right
        const QRectF c(-400, 100, 640, 360);
        add(ArtLayer::Line, { rect(black, a), rect(black, b), rect(black, c), line(black, { 0, 0 }, { 5, 5 }) });
        const QVector<QRectF> rects = layout::findFrameRectangles(*doc);
        QCOMPARE(rects.size(), 3);
        QCOMPARE(rects[1], b);
        const int undoBefore = count();
        QVERIFY(layout::keyCameraFrames(doc, rects, { 0, 12, 24 }));
        QCOMPARE(count(), undoBefore + 1);
        const Scene &scene = doc->scene();
        QCOMPARE(scene.camera.channel(Channel::PosX).keys().size(), 3);
        QVERIFY(scene.camera.hasKeyAt(12));
        // At each key the camera shows exactly its rectangle.
        const QVector<QRectF> wanted { a, b, c };
        const int frames[] = { 0, 12, 24 };
        for (int i = 0; i < 3; ++i) {
            const QTransform t = scene.cameraToOutput(frames[i]);
            const QPointF tl = t.map(wanted[i].topLeft());
            const QPointF br = t.map(wanted[i].bottomRight());
            QVERIFY(std::abs(tl.x()) < 0.5 && std::abs(tl.y()) < 0.5);
            QVERIFY(std::abs(br.x() - scene.width) < 0.5 && std::abs(br.y() - scene.height) < 0.5);
        }
        // Between the keys the camera moves.
        QVERIFY(scene.camera.channel(Channel::PosX).valueAt(6) > scene.camera.channel(Channel::PosX).valueAt(0));
        doc->undoStack()->undo();
        QVERIFY(!doc->scene().camera.isAnimated());
        // Needs two rectangles at least.
        QVERIFY(!layout::keyCameraFrames(doc, { a }, { 0 }));
    }
    void frameRectanglesHonourSelection()
    {
        const QRectF a(-100, -100, 200, 100), b(0, 0, 100, 100);
        VectorStroke sa = rect(black, a), sb = rect(black, b);
        add(ArtLayer::Line, { sa, sb });
        sel::ItemSet set;
        set.add(ArtLayer::Line, drawing()->layer(ArtLayer::Line).strokes[1].uid);
        const QVector<QRectF> only = layout::findFrameRectangles(*doc, &set);
        QCOMPARE(only.size(), 1);
        QCOMPARE(only[0], b);
        // A zig-zag is not a frame.
        add(ArtLayer::Line, { noteart::makeStroke({ { 0, 0 }, { 50, 20 }, { 10, 70 }, { 0, 0 } }, black, 2, false) });
        QCOMPARE(layout::findFrameRectangles(*doc).size(), 2);
    }

    // ---- 6. Options bars -------------------------------------------------------------------------
    void optionsBarsExist()
    {
        PencilTool pencil;
        EraserTool eraser;
        ctx(pencil);
        ctx(eraser);
        AnnotateTool annotate;
        ctx(annotate);
        PaintToolPaint paint;
        ctx(paint);
        RectangleTool rectangle;
        ctx(rectangle);
        SelectTool select;
        ctx(select);
        QWidget parent;
        for (Tool *t : QList<Tool *> { &pencil, &eraser, &annotate, &paint, &rectangle, &select }) {
            QWidget *bar = t->createOptionsBar(&parent);
            QVERIFY2(bar, qPrintable(t->id()));
            QCOMPARE(bar->parent(), &parent);
            delete bar;
        }
    }
    void settingsRoundTrip()
    {
        EraserTool a, b;
        a.settings().eraseOnly = 3;
        a.settings().eraseMode = 2;
        a.settings().tolerance = 77;
        b.fromVariant(a.toVariant());
        QCOMPARE(b.settings().eraseOnly, 3);
        QCOMPARE(b.settings().eraseMode, 2);
        QCOMPARE(b.settings().tolerance, 77);
        PencilTool p, q;
        p.settings().traceLine = 3;
        q.fromVariant(p.toVariant());
        QCOMPARE(q.settings().traceLine, 3);
    }
    void noCrashOnEmptyOrNonDrawingLayers()
    {
        // Empty scene state: no drawing in the cell.
        EraserTool eraser;
        ctx(eraser);
        eraser.settings().eraseMode = EraserTool::Segment;
        QVERIFY(!eraser.eraseSegmentAt({ 0, 0 }));
        QVERIFY(!eraser.eraseLasso({ { 0, 0 }, { 10, 0 }, { 10, 10 } }));
        QVERIFY(!tracelines::convertTraceLines(doc, doc->currentLayerUid(), {}));
        QVERIFY(layout::findFrameRectangles(*doc).isEmpty());
        // A group layer is not a drawing layer.
        Layer *g = doc->addLayer(LayerType::Group, QStringLiteral("G"));
        doc->setCurrentLayer(g->uid);
        AnnotateTool annotate;
        ctx(annotate);
        QVERIFY(!annotate.addArrow({ 0, 0 }, { 50, 0 }));
        PencilTool pencil;
        ctx(pencil);
        pencil.setTraceLine(1);
        QVERIFY(g->subLayers.isEmpty());
        QCOMPARE(tracelines::activateTraceLayer(doc), Uid(0));
    }
};

QTEST_MAIN(TestLinePaint)
#include "tst_line_paint.moc"
