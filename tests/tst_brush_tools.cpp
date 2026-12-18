// Brush, Eraser and Pencil tools on brush presets: preset switching, raster
// and vector strokes, eraser presets, the Tool brush API and quick resize.

#include "app/shell/CanvasInteraction.h"
#include "core/BrushLibrary.h"
#include "core/Document.h"
#include "geom/BrushVectorStroke.h"
#include "tools/BrushTool.h"
#include "tools/drawing/EraserTool.h"
#include "tools/drawing/PencilTool.h"

#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include <cmath>

using namespace wp;

namespace {

ToolEvent ev(double x, double y, float pressure = 1.0f, qint64 t = 0)
{
    ToolEvent e;
    e.stagePos = QPointF(x, y);
    e.viewPos = e.stagePos;
    e.pressure = pressure;
    e.rawPressure = pressure;
    e.timestampMs = t;
    return e;
}

void drag(Tool &tool, const QVector<QPointF> &pts, float pressure = 1.0f)
{
    qint64 t = 0;
    tool.press(ev(pts.first().x(), pts.first().y(), pressure, t));
    for (int i = 1; i < pts.size(); ++i)
        tool.move(ev(pts[i].x(), pts[i].y(), pressure, t += 8));
    tool.release(ev(pts.last().x(), pts.last().y(), pressure, t += 8));
}

QVector<QPointF> line(double x0, double x1, double y, int steps = 20)
{
    QVector<QPointF> pts;
    for (int i = 0; i <= steps; ++i)
        pts.push_back(QPointF(x0 + (x1 - x0) * i / steps, y));
    return pts;
}

int paintedPixels(const BitmapCanvas &bm)
{
    int n = 0;
    const QImage img = bm.image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    for (int y = 0; y < img.height(); ++y) {
        const auto *row = reinterpret_cast<const QRgb *>(img.constScanLine(y));
        for (int x = 0; x < img.width(); ++x)
            n += qAlpha(row[x]) > 0;
    }
    return n;
}

} // namespace

class TestBrushTools : public QObject {
    Q_OBJECT

    QTemporaryDir m_dir;
    Document *m_doc = nullptr;

    Drawing *drawing() { return m_doc->currentLayer()->drawingAt(m_doc->currentFrame()); }
    void makeDoc(ArtMode mode)
    {
        delete m_doc;
        m_doc = new Document;
        m_doc->resetScene(Scene::createDefault());
        Layer *layer = m_doc->currentLayer();
        const QString name = m_doc->createDrawing(layer->uid, 0);
        m_doc->exposeDrawing(layer->uid, 0, 5, name);
        m_doc->setCurrentFrame(0);
        layer->artMode[size_t(int(ArtLayer::Line))] = mode;
        m_doc->setCurrentArtLayer(ArtLayer::Line);
    }
    template <class T> T *tool()
    {
        auto *t = new T;
        t->setContext(m_doc, nullptr, nullptr);
        t->setParent(m_doc);
        return t;
    }

private slots:
    void initTestCase()
    {
        BrushLibrary::instance()->setUserFolder(m_dir.path());
    }
    void cleanupTestCase() { delete m_doc; }

    void symmetricPainting()
    {
        for (auto mode : { ArtMode::Bitmap, ArtMode::Vector }) {
            for (bool pencil : { false, true }) {
                makeDoc(mode);
                auto g = Guide::create(Guide::Type::SymmetryRotation);
                g.origin = { 10, 20 };
                g.sectors = 4;
                m_doc->scene().guides.append(g);
                auto *layer = m_doc->currentLayer();
                layer->transform.channel(Channel::PosX).setBaseValue(15);
                Tool *pen = pencil ? static_cast<Tool *>(tool<PencilTool>()) : tool<BrushTool>();
                pen->setBrushSize(6);
                const int before = m_doc->undoStack()->index();
                drag(*pen, line(40, 80, 20));
                QCOMPARE(m_doc->undoStack()->index(), before + 1);
                const auto &art = drawing()->layer(ArtLayer::Line);
                if (mode == ArtMode::Vector) {
                    QCOMPARE(art.strokes.size(), 4);
                    QSet<Uid> ids;
                    for (const auto &stroke : art.strokes)
                        ids.insert(stroke.uid);
                    QCOMPARE(ids.size(), 4);
                } else {
                    const auto &bm = art.bitmap;
                    for (const QPointF &stage : { QPointF(55, 20), QPointF(10, 65),
                             QPointF(-35, 20), QPointF(10, -25) }) {
                        const auto sample = bm.toPixel(stage - QPointF(15, 0)).toPoint();
                        QVERIFY(bm.image.rect().contains(sample));
                        QVERIFY(qAlpha(bm.image.pixel(sample)) > 0);
                    }
                }
                m_doc->undoStack()->undo();
                QVERIFY(drawing()->layer(ArtLayer::Line).isEmpty());
                m_doc->undoStack()->redo();
                QVERIFY(!drawing()->layer(ArtLayer::Line).isEmpty());
            }
        }
    }

    void releaseIncludesLastPointerPosition()
    {
        for (const auto mode : { ArtMode::Vector, ArtMode::Bitmap }) {
            makeDoc(mode);
            auto *brush = tool<BrushTool>();
            brush->press(ev(1, 0, 1, 10));
            brush->release(ev(140, 0, 0, 20));
            const auto &art = drawing()->layer(ArtLayer::Line);
            if (mode == ArtMode::Vector) {
                QVERIFY(!art.strokes.isEmpty());
                QVERIFY(art.strokes.first().bounds().right() > 120);
            } else {
                const auto &b = art.bitmap;
                const QPoint end = b.toPixel({ 124, 0 }).toPoint();
                QVERIFY(b.image.rect().contains(end));
                QVERIFY(qAlpha(b.image.pixel(end)) > 0);
            }
        }
    }

    void presetSwitchChangesWhatTheBrushDraws()
    {
        makeDoc(ArtMode::Vector);
        BrushLibrary *lib = BrushLibrary::instance();
        BrushPreset thin = BrushPreset::defaultPen();
        thin.id = QStringLiteral("test.thin");
        thin.name = QStringLiteral("Thin");
        thin.size = 4;
        thin.opacity = 1.0;
        thin.builtin = false;
        BrushPreset thick = thin;
        thick.id = QStringLiteral("test.thick");
        thick.name = QStringLiteral("Thick");
        thick.size = 20;
        thick.opacity = 0.5;
        lib->addPreset(thin);
        lib->addPreset(thick);
        auto *brush = tool<BrushTool>();

        lib->setCurrentPresetId(QStringLiteral("brush"), QStringLiteral("test.thin"));
        QCOMPARE(brush->brushSize(), 4.0);
        drag(*brush, line(0, 100, 0));
        lib->setCurrentPresetId(QStringLiteral("brush"), QStringLiteral("test.thick"));
        QCOMPARE(brush->brushSize(), 20.0);
        QCOMPARE(brush->brushOpacity(), 0.5);
        drag(*brush, line(0, 100, 50));

        const auto &strokes = drawing()->layer(ArtLayer::Line).strokes;
        QCOMPARE(strokes.size(), 2);
        QVERIFY(strokes[1].width > strokes[0].width * 3);
        QVERIFY(strokes[1].opacity < strokes[0].opacity);
    }

    void sizeChangeChangesThePreset()
    {
        BrushLibrary *lib = BrushLibrary::instance();
        auto *brush = tool<BrushTool>();
        lib->setCurrentPresetId(QStringLiteral("brush"), QStringLiteral("test.thin"));
        QSignalSpy spy(brush, &Tool::optionsChanged);
        brush->setBrushSize(33);
        QVERIFY(spy.count() >= 1);
        QCOMPARE(brush->brushSize(), 33.0);
        brush->flushPreset();
        QCOMPARE(lib->preset(QStringLiteral("test.thin"))->size, 33.0);
        QVERIFY(brush->hasBrushSize() && brush->hasBrushOpacity());
        brush->setBrushSize(10000);
        QCOMPARE(brush->brushSize(), brush->brushSizeMaximum());
        brush->setBrushSize(33);
        brush->flushPreset();
    }

    void rasterStrokePaintsThroughTheEngine()
    {
        makeDoc(ArtMode::Bitmap);
        BrushLibrary *lib = BrushLibrary::instance();
        BrushPreset p = BrushPreset::defaultPen();
        p.id = QStringLiteral("test.raster");
        p.name = QStringLiteral("Raster");
        p.builtin = false;
        p.size = 12;
        lib->addPreset(p);
        lib->setCurrentPresetId(QStringLiteral("brush"), QStringLiteral("test.raster"));
        auto *brush = tool<BrushTool>();
        drag(*brush, line(0, 120, 0));
        const BitmapCanvas &bm = drawing()->layer(ArtLayer::Line).bitmap;
        QVERIFY(!bm.isNull());
        QVERIFY(paintedPixels(bm) > 500);
        QVERIFY(drawing()->layer(ArtLayer::Line).strokes.isEmpty());
        // One undo step removes it.
        m_doc->undoStack()->undo();
        QCOMPARE(drawing() ? paintedPixels(drawing()->layer(ArtLayer::Line).bitmap) : 0, 0);
    }

    void vectorStrokeGetsEndTaper()
    {
        BrushPreset p = BrushPreset::defaultPen();
        p.size = 10;
        p.sizeDynamic = BrushDynamic();
        p.taperEnd = 60;
        p.smoothing = 0;
        QVector<PenSample> samples;
        for (int i = 0; i <= 40; ++i) {
            PenSample s;
            s.pos = QPointF(i * 5.0, 0);
            samples.push_back(s);
        }
        const VectorStroke s = geom::buildBrushVectorStroke(p, samples, 1, 1.0);
        QVERIFY(s.points.size() > 10);
        const float mid = s.points[s.points.size() / 2].pressure;
        const float end = s.points.last().pressure;
        QVERIFY(std::abs(mid - 1.0f) < 1e-4);
        QVERIFY(end < 0.2f);
        QVERIFY(end < s.points[s.points.size() - 3].pressure);
        QCOMPARE(s.opacity, 1.0f);
    }

    void vectorSpeedFeedsTheDynamics()
    {
        BrushPreset p = BrushPreset::defaultPen();
        p.size = 10;
        p.smoothing = 0;
        p.sizeDynamic = BrushDynamic();
        p.sizeDynamic.input = PenInput::Velocity;
        p.sizeDynamic.minimum = 0.2;
        p.sizeDynamic.curve = ResponseCurve::linear();
        p.velocityRange = 1000;
        auto build = [&](qint64 dtMs) {
            QVector<PenSample> samples;
            for (int i = 0; i < 12; ++i) {
                PenSample s;
                s.pos = QPointF(i * 10.0, 0);
                s.timeMs = i * dtMs;
                samples.push_back(s);
            }
            return geom::buildBrushVectorStroke(p, samples, 1, 1.0);
        };
        const VectorStroke slow = build(100); // 100 px/s
        const VectorStroke fast = build(5); // 2000 px/s
        QVERIFY(fast.points[8].pressure > slow.points[8].pressure + 0.2f);
    }

    void blendPresetOnVectorIsRefused()
    {
        makeDoc(ArtMode::Vector);
        BrushLibrary *lib = BrushLibrary::instance();
        lib->setCurrentPresetId(QStringLiteral("brush"), QStringLiteral("builtin.blend"));
        auto *brush = tool<BrushTool>();
        QCOMPARE(brush->preset().blend, BrushBlend::Smudge);
        const int before = drawing()->layer(ArtLayer::Line).strokes.size();
        drag(*brush, line(0, 50, 0));
        QCOMPARE(drawing()->layer(ArtLayer::Line).strokes.size(), before);
        lib->setCurrentPresetId(QStringLiteral("brush"), QStringLiteral("test.thin"));
    }

    void eraserPresetErasesBitmapPixels()
    {
        makeDoc(ArtMode::Bitmap);
        BrushLibrary *lib = BrushLibrary::instance();
        lib->setCurrentPresetId(QStringLiteral("brush"), QStringLiteral("test.raster"));
        auto *brush = tool<BrushTool>();
        drag(*brush, line(0, 120, 0));
        const BitmapCanvas &bm = drawing()->layer(ArtLayer::Line).bitmap;
        const int painted = paintedPixels(bm);
        QVERIFY(painted > 500);

        lib->setCurrentPresetId(QStringLiteral("eraser"), QStringLiteral("builtin.eraser-hard"));
        auto *eraser = tool<EraserTool>();
        eraser->settings().size = 24;
        eraser->settings().pressureSize = false;
        drag(*eraser, line(30, 90, 0));
        QVERIFY(paintedPixels(drawing()->layer(ArtLayer::Line).bitmap) < painted);
        QVERIFY(eraser->hasBrushSize());
    }

    void toolBrushApiForEraserAndPencil()
    {
        makeDoc(ArtMode::Vector);
        auto *eraser = tool<EraserTool>();
        auto *pencil = tool<PencilTool>();
        for (Tool *t : { static_cast<Tool *>(eraser), static_cast<Tool *>(pencil) }) {
            QVERIFY(t->hasBrushSize());
            QSignalSpy spy(t, &Tool::optionsChanged);
            t->setBrushSize(17);
            QCOMPARE(t->brushSize(), 17.0);
            QCOMPARE(spy.count(), 1);
            t->setBrushSize(0);
            QCOMPARE(t->brushSize(), 0.5);
        }
        QVERIFY(!pencil->hasBrushOpacity());
    }

    void quickResizeUsesTheBrushApi()
    {
        makeDoc(ArtMode::Vector);
        using namespace quickresize;
        auto *eraser = tool<EraserTool>();
        auto *pencil = tool<PencilTool>();
        QVERIFY(sizeOf(eraser).has_value());
        QVERIFY(sizeOf(pencil).has_value());
        QVERIFY(!opacityOf(pencil).has_value());
        setSize(eraser, dragSize(*sizeOf(eraser), 50));
        QVERIFY(eraser->brushSize() > 20);
        setSize(pencil, 1000);
        QCOMPARE(pencil->brushSize(), kMaxSize);
        QVERIFY(!sizeOf(nullptr).has_value());
    }
};

QTEST_MAIN(TestBrushTools)
#include "tst_brush_tools.moc"
