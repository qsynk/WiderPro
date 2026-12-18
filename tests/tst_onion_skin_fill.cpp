#include "core/Document.h"
#include "render/Renderer.h"
#include <QPainter>
#include "io/ProjectIO.h"
#include "tools/annotate/NoteArt.h"
#include "tools/inkpaint/DropperTool.h"
#include "tools/inkpaint/OnionSkinSample.h"
#include "tools/inkpaint/PaintTool.h"

#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QUndoStack>

#include <cmath>

using namespace wp;

namespace {

void setVectorLayer(Layer *l)
{
    if (l)
        l->artMode = { ArtMode::Vector, ArtMode::Vector, ArtMode::Vector, ArtMode::Vector };
}

VectorStroke makeClosedRect(ColorId c, const QRectF &r, double width = 3.0)
{
    VectorStroke s = noteart::makeStroke(
        { r.topLeft(), r.topRight(), r.bottomRight(), r.bottomLeft(), r.topLeft() }, c, width,
        false);
    s.closed = true;
    return s;
}

FillRegion makeFillRect(ColorId c, const QRectF &r)
{
    FillRegion f;
    f.uid = newUid();
    f.color = c;
    f.path.addRect(r);
    return f;
}

BitmapCanvas makeBitmapRect(const QRect &stageBounds, const QColor &fill, const QColor &border = {})
{
    QImage img(stageBounds.width(), stageBounds.height(), QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    if (fill.isValid() && fill.alpha() > 0)
        img.fill(fill);
    if (border.isValid() && border.alpha() > 0) {
        const QRgb b = qPremultiply(border.rgba());
        for (int x = 0; x < img.width(); ++x) {
            for (int t = 0; t < 2; ++t) {
                img.setPixel(x, t, b);
                img.setPixel(x, img.height() - 1 - t, b);
            }
        }
        for (int y = 0; y < img.height(); ++y) {
            for (int t = 0; t < 2; ++t) {
                img.setPixel(t, y, b);
                img.setPixel(img.width() - 1 - t, y, b);
            }
        }
    }
    return { img, QPointF(stageBounds.topLeft()), 1.0 };
}

QColor sampleBitmap(const BitmapCanvas &bm, const QPointF &local)
{
    if (bm.isNull())
        return {};
    const QPoint px = bm.toPixel(local).toPoint();
    if (!bm.image.rect().contains(px))
        return {};
    return QColor::fromRgba(qUnpremultiply(bm.image.pixel(px)));
}

} // namespace

class TestOnionSkinFill : public QObject {
    Q_OBJECT

private:
    static void resetToolSettings()
    {
        auto &ds = DropperTool::settings();
        ds = {};
        auto &ps = PaintTool::settings();
        ps = {};
    }

private slots:
    void initTestCase() { QStandardPaths::setTestModeEnabled(true); }

    void cleanup() { resetToolSettings(); }

    void ignoreColorizeKeys()
    {
        Document doc;
        doc.setSceneSettings(320, 240, 24, 3, Qt::white);
        Layer *layer = doc.currentLayer();
        QVERIFY(layer);
        doc.clearCells(layer->uid, 0, 2);
        const auto mask = doc.addSubLayer(layer->uid, "Keys",
            SubLayerDef::Role::ColorizeMask, ArtLayer::Overlay, ArtMode::Bitmap);
        QVERIFY(mask);
        const auto name = doc.createDrawing(layer->uid, 0);
        auto *drawing = layer->findDrawing(name);
        QVERIFY(drawing);
        const auto keys = makeBitmapRect(QRect(-5, -5, 10, 10), Qt::red);
        drawing->subArt[mask].bitmap = keys;
        doc.setCurrentFrame(1);
        OnionSkinSettings s;
        s.enabled = true;
        doc.setOnionSkin(s);
        QVERIFY(!onionskin::sampleFillColor(doc, {}, true, 1., true).valid);
        drawing->layer(ArtLayer::Colour).bitmap = keys;
        QVERIFY(onionskin::sampleFillColor(doc, {}).valid);
    }

    void cycleWrapsRenderedAndSampledFrames()
    {
        Document doc;
        doc.setSceneSettings(320, 240, 24, 4, Qt::white);
        auto *layer = doc.currentLayer();
        QVERIFY(layer);
        doc.clearCells(layer->uid, 0, 3);
        const auto name = doc.createDrawing(layer->uid, 3);
        auto *d = layer->findDrawing(name);
        QVERIFY(d);
        layer->artMode[int(ArtLayer::Colour)] = ArtMode::Bitmap;
        const QColor paint(32, 77, 204);
        d->layer(ArtLayer::Colour).bitmap = makeBitmapRect(QRect(-8, -8, 16, 16), paint);
        doc.setCurrentFrame(0);
        OnionSkinSettings s;
        s.enabled = true;
        s.previous = 1;
        s.next = 0;
        s.mode = OnionSkinSettings::Mode::Original;
        s.opacity = 1;
        auto rendered = [&] {
            QImage image(40, 40, QImage::Format_ARGB32_Premultiplied);
            image.fill(Qt::transparent);
            QPainter p(&image);
            p.translate(20, 20);
            Renderer::drawOnionSkins(p, doc.scene(), *layer, 0, s);
            p.end();
            return image.pixelColor(20, 20);
        };
        QCOMPARE(rendered().alpha(), 0);
        s.cycle = true;
        doc.setOnionSkin(s);
        QCOMPARE(rendered(), paint);
        const auto sample = onionskin::sampleFillColor(doc, {});
        QVERIFY(sample.valid);
        QCOMPARE(sample.frame, 3);
        QCOMPARE(sample.color, paint);
        s.previousOpacities = { 0. };
        doc.setOnionSkin(s);
        QCOMPARE(rendered().alpha(), 0);
        QVERIFY(!onionskin::sampleFillColor(doc, {}).valid);
        s.previousOpacities.clear();
        s.next = 10;
        layer->exposure[2] = name;
        QCOMPARE(onionskin::visibleSkins(*layer, 0, s).size(), 1);
        s.byDrawings = false;
        QCOMPARE(onionskin::visibleSkins(*layer, 0, s).size(), 2);
        layer->exposure[0] = name;
        layer->exposure[3].clear();
        s.previous = 0;
        const auto forward = onionskin::visibleSkins(*layer, 3, s);
        QVERIFY(!forward.isEmpty());
        QCOMPARE(forward.first().frame, 0);
        s.byDrawings = true;
        layer->exposure.fill(name);
        QVERIFY(onionskin::visibleSkins(*layer, 0, s).isEmpty());
        layer->exposure.resize(1);
        QVERIFY(onionskin::visibleSkins(*layer, 0, s).isEmpty());
    }

    void dropperPicksUntintedVectorAndBitmapOnionSkin()
    {
        Document doc;
        doc.setSceneSettings(320, 240, 24, 12, Qt::white);
        Layer *layer = doc.currentLayer();
        QVERIFY(layer);
        setVectorLayer(layer);
        doc.clearCells(layer->uid, 0, 11);

        ColorId black = 0, red = 0, blue = 0;
        doc.modifyPalettes(QStringLiteral("Palette"), [&](PaletteList &list) {
            black = list.palettes.first().addSolid(QStringLiteral("Black"), Qt::black);
            red = list.palettes.first().addSolid(QStringLiteral("Red"), QColor(220, 40, 50));
            blue = list.palettes.first().addSolid(QStringLiteral("Blue"), QColor(30, 80, 210));
        });
        doc.setCurrentColor(black);

        // Frame 0: red vector fill on left, unswatched green bitmap fill on right.
        const QColor unswatchedGreen(52, 168, 83);
        {
            const QString n0 = doc.createDrawing(layer->uid, 0);
            Drawing *d0 = layer->findDrawing(n0);
            QVERIFY(d0);
            const Drawing before = *d0;
            d0->layer(ArtLayer::Line).strokes.push_back(makeClosedRect(black, QRectF(-80, -30, 60, 60)));
            d0->layer(ArtLayer::Colour).fills.push_back(makeFillRect(red, QRectF(-80, -30, 60, 60)));
            d0->layer(ArtLayer::Colour).bitmap = makeBitmapRect(QRect(20, -30, 60, 60), unswatchedGreen);
            doc.commitDrawing(layer->uid, d0->name, before, QStringLiteral("setup f0"));
        }

        // Frame 1 is empty; enable heavily tinted onion skins (Wash + KeyColours).
        doc.setCurrentFrame(1);
        QVERIFY(layer->drawingAt(1) == nullptr);
        OnionSkinSettings os = doc.onionSkin();
        os.enabled = true;
        os.previous = 1;
        os.next = 1;
        os.mode = OnionSkinSettings::Mode::Wash;
        os.previousColor = QColor(0, 255, 255); // strong cyan wash
        doc.setOnionSkin(os);

        DropperTool dropper;
        dropper.setContext(&doc, nullptr, nullptr);

        // Mode Off: hits canvas background white, not onion skin.
        DropperTool::settings().onionSkinMode = DropperTool::OnionSkinMode::Off;
        const auto offSample = dropper.sample(QPointF(-50, 0));
        QVERIFY(offSample.valid);
        QVERIFY(!offSample.fromOnionSkin);
        QCOMPARE(offSample.color, QColor(Qt::white));

        // Mode Fallback (default): picks untinted red swatch from frame 0 onion skin.
        DropperTool::settings().onionSkinMode = DropperTool::OnionSkinMode::Fallback;
        const auto vecSample = dropper.sample(QPointF(-50, 0));
        QVERIFY(vecSample.valid);
        QVERIFY(vecSample.fromOnionSkin);
        QCOMPARE(vecSample.id, red);
        QCOMPARE(vecSample.color, QColor(220, 40, 50));
        QCOMPARE(vecSample.onionFrame, 0);
        QVERIFY(dropper.pick(QPointF(-50, 0)));
        QCOMPARE(doc.currentColor(), red);

        // Switch to KeyColours mode: still picks untinted bitmap colour and adds a swatch.
        os.mode = OnionSkinSettings::Mode::KeyColours;
        doc.setOnionSkin(os);
        const int swatchesBefore = doc.scene().palettes.palettes.first().swatches.size();
        const auto bmSample = dropper.sample(QPointF(50, 0));
        QVERIFY(bmSample.valid);
        QVERIFY(bmSample.fromOnionSkin);
        QCOMPARE(bmSample.id, ColorId(0));
        QCOMPARE(bmSample.color, unswatchedGreen);
        QVERIFY(dropper.pick(QPointF(50, 0)));
        QCOMPARE(doc.scene().palettes.palettes.first().swatches.size(), swatchesBefore + 1);
        QCOMPARE(doc.scene().palettes.colorOf(doc.currentColor()), unswatchedGreen);

        // Add current-frame blue fill on frame 1 at (-50, 0):
        // Fallback picks current-frame blue, while Shift/Prefer still picks onion-skin red!
        {
            const QString n1 = doc.createDrawing(layer->uid, 1);
            Drawing *d1 = layer->findDrawing(n1);
            QVERIFY(d1);
            const Drawing before = *d1;
            d1->layer(ArtLayer::Colour).fills.push_back(makeFillRect(blue, QRectF(-80, -30, 60, 60)));
            doc.commitDrawing(layer->uid, d1->name, before, QStringLiteral("setup f1"));
        }
        const auto curSample = dropper.sample(QPointF(-50, 0), false);
        QVERIFY(curSample.valid);
        QVERIFY(!curSample.fromOnionSkin);
        QCOMPARE(curSample.id, blue);

        const auto preferSample = dropper.sample(QPointF(-50, 0), true);
        QVERIFY(preferSample.valid);
        QVERIFY(preferSample.fromOnionSkin);
        QCOMPARE(preferSample.id, red);
        QVERIFY(dropper.pickFromOnionSkin(QPointF(-50, 0)));
        QCOMPARE(doc.currentColor(), red);

        // Per-offset opacity = 0 hides that skin from sampling.
        os.previousOpacities = { 0.0 };
        doc.setOnionSkin(os);
        QVERIFY(!dropper.sampleOnionSkin(QPointF(-50, 0)).valid);

        // Restore opacity, test markFilter exclusion.
        os.previousOpacities.clear();
        os.markFilter = MarkFilter::Keys; // frame 0 drawing has DrawingMark::None
        doc.setOnionSkin(os);
        QVERIFY(!dropper.sampleOnionSkin(QPointF(-50, 0)).valid);
        os.markFilter = MarkFilter::All;
        doc.setOnionSkin(os);
        QVERIFY(dropper.sampleOnionSkin(QPointF(-50, 0)).valid);

        // Adjacent cut image fallback when frame == 0.
        QImage cutImg(320, 240, QImage::Format_ARGB32_Premultiplied);
        cutImg.fill(QColor(180, 120, 40));
        os.previousCut = cutImg;
        os.next = 0;
        doc.setOnionSkin(os);
        doc.setCurrentFrame(0);
        const auto cutSample = onionskin::sampleFillColor(doc, QPointF(0, 0));
        QVERIFY(cutSample.valid);
        QVERIFY(cutSample.fromCut);
        QCOMPARE(cutSample.color, QColor(180, 120, 40));

        // DropperTool QSettings round-trip.
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        {
            QSettings qs(dir.filePath("dropper.ini"), QSettings::IniFormat);
            DropperTool::settings().onionSkinMode = DropperTool::OnionSkinMode::Prefer;
            dropper.saveSettings(qs);
            DropperTool::settings().onionSkinMode = DropperTool::OnionSkinMode::Off;
            dropper.loadSettings(qs);
            QCOMPARE(DropperTool::settings().onionSkinMode, DropperTool::OnionSkinMode::Prefer);
        }
    }

    void paintToolPicksFromOnionSkinAndUndoesAtomically()
    {
        Document doc;
        doc.setSceneSettings(320, 240, 24, 12, Qt::white);
        Layer *vecLayer = doc.currentLayer();
        QVERIFY(vecLayer);
        setVectorLayer(vecLayer);
        doc.clearCells(vecLayer->uid, 0, 11);

        ColorId black = 0, red = 0;
        doc.modifyPalettes(QStringLiteral("Palette"), [&](PaletteList &list) {
            black = list.palettes.first().addSolid(QStringLiteral("Black"), Qt::black);
            red = list.palettes.first().addSolid(QStringLiteral("Red"), QColor(215, 45, 55));
        });
        doc.setCurrentColor(black);

        // Vector layer: frame 0 painted red, frame 1 distinct unpainted closed rect.
        const QRectF box(-40, -40, 80, 80);
        {
            const QString n0 = doc.createDrawing(vecLayer->uid, 0);
            Drawing *d0 = vecLayer->findDrawing(n0);
            QVERIFY(d0);
            const Drawing before = *d0;
            d0->layer(ArtLayer::Line).strokes.push_back(makeClosedRect(black, box));
            d0->layer(ArtLayer::Colour).fills.push_back(makeFillRect(red, box));
            doc.commitDrawing(vecLayer->uid, d0->name, before, QStringLiteral("f0 vec"));
        }
        {
            const QString n1 = doc.createDrawing(vecLayer->uid, 1);
            Drawing *d1 = vecLayer->findDrawing(n1);
            QVERIFY(d1);
            const Drawing before = *d1;
            d1->layer(ArtLayer::Line).strokes.push_back(makeClosedRect(black, box));
            doc.commitDrawing(vecLayer->uid, d1->name, before, QStringLiteral("f1 vec"));
        }

        doc.setCurrentFrame(1);
        OnionSkinSettings os = doc.onionSkin();
        os.enabled = true;
        os.previous = 1;
        os.mode = OnionSkinSettings::Mode::Wash;
        doc.setOnionSkin(os);

        doc.setCurrentArtLayer(ArtLayer::Colour);
        PaintTool paint(PaintTool::Mode::PaintUnpainted);
        paint.setContext(&doc, nullptr, nullptr);
        PaintTool::settings().onionSkinColour = true;

        const int undoBeforeVec = doc.undoStack()->count();
        QVERIFY(paint.applyAt(QPointF(0, 0)));
        QCOMPARE(doc.undoStack()->count(), undoBeforeVec + 1);
        QCOMPARE(doc.currentColor(), red);
        const Drawing *d1 = vecLayer->drawingAt(1);
        QVERIFY(d1);
        QCOMPARE(d1->layer(ArtLayer::Colour).fills.size(), 1);
        QCOMPARE(d1->layer(ArtLayer::Colour).fills.first().color, red);

        // Undo removes the fill cleanly; redo restores it.
        doc.undoStack()->undo();
        QVERIFY(vecLayer->drawingAt(1)->layer(ArtLayer::Colour).fills.isEmpty());
        doc.undoStack()->redo();
        QCOMPARE(vecLayer->drawingAt(1)->layer(ArtLayer::Colour).fills.size(), 1);
        QCOMPARE(vecLayer->drawingAt(1)->layer(ArtLayer::Colour).fills.first().color, red);

        // Bitmap layer: frame 0 has unswatched teal paint inside a black border;
        // frame 1 has empty interior inside a black border.
        Layer *bmLayer = doc.addLayer(LayerType::Drawing, QStringLiteral("BitmapCel"));
        QVERIFY(bmLayer);
        const Uid bmLayerUid = bmLayer->uid;
        bmLayer->artMode[int(ArtLayer::Colour)] = ArtMode::Bitmap;
        doc.clearCells(bmLayerUid, 0, 11);
        doc.setCurrentLayer(bmLayerUid);
        doc.setCurrentArtLayer(ArtLayer::Colour);

        const QColor teal(32, 178, 170);
        const QRect bmBox(-30, -30, 60, 60);
        {
            const QString n0 = doc.createDrawing(bmLayerUid, 0);
            Drawing *d0 = bmLayer->findDrawing(n0);
            QVERIFY(d0);
            const Drawing before = *d0;
            d0->layer(ArtLayer::Colour).bitmap = makeBitmapRect(bmBox, teal, Qt::black);
            doc.commitDrawing(bmLayerUid, d0->name, before, QStringLiteral("f0 bm"));
        }
        {
            const QString n1 = doc.createDrawing(bmLayerUid, 1);
            Drawing *d1b = bmLayer->findDrawing(n1);
            QVERIFY(d1b);
            const Drawing before = *d1b;
            d1b->layer(ArtLayer::Colour).bitmap = makeBitmapRect(bmBox, QColor(), Qt::black);
            doc.commitDrawing(bmLayerUid, d1b->name, before, QStringLiteral("f1 bm"));
        }

        doc.setCurrentFrame(1);
        const int swatchesBefore = doc.scene().palettes.palettes.first().swatches.size();
        const int undoBeforeBm = doc.undoStack()->count();
        PaintTool paintBm(PaintTool::Mode::Paint);
        paintBm.setContext(&doc, nullptr, nullptr);
        PaintTool::settings().onionSkinColour = true;
        QVERIFY(paintBm.applyAt(QPointF(0, 0)));

        // Single undo macro added both the new swatch and the bitmap fill.
        QCOMPARE(doc.undoStack()->count(), undoBeforeBm + 1);
        QCOMPARE(doc.scene().palettes.palettes.first().swatches.size(), swatchesBefore + 1);
        const ColorId tealId = doc.currentColor();
        QCOMPARE(doc.scene().palettes.colorOf(tealId), teal);
        QCOMPARE(sampleBitmap(bmLayer->drawingAt(1)->layer(ArtLayer::Colour).bitmap, QPointF(0, 0)),
            teal);

        // Single undo removes both the bitmap fill AND the newly created swatch!
        doc.undoStack()->undo();
        QCOMPARE(doc.scene().palettes.palettes.first().swatches.size(), swatchesBefore);
        QCOMPARE(sampleBitmap(bmLayer->drawingAt(1)->layer(ArtLayer::Colour).bitmap, QPointF(0, 0))
                     .alpha(),
            0);

        // Single redo restores both!
        doc.undoStack()->redo();
        QCOMPARE(doc.scene().palettes.palettes.first().swatches.size(), swatchesBefore + 1);
        QCOMPARE(doc.scene().palettes.colorOf(tealId), teal);
        QCOMPARE(sampleBitmap(bmLayer->drawingAt(1)->layer(ArtLayer::Colour).bitmap, QPointF(0, 0)),
            teal);

        // PaintTool QSettings round-trip.
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        {
            QSettings qs(dir.filePath("paint.ini"), QSettings::IniFormat);
            PaintTool::settings().onionSkinColour = true;
            paintBm.saveSettings(qs);
            PaintTool::settings().onionSkinColour = false;
            paintBm.loadSettings(qs);
            QVERIFY(PaintTool::settings().onionSkinColour);
        }
    }

    void heldCelsAndByDrawings()
    {
        Document doc;
        doc.setSceneSettings(320, 240, 24, 12, Qt::white);
        Layer *layer = doc.currentLayer();
        QVERIFY(layer);
        setVectorLayer(layer);

        ColorId black = 0, gold = 0, magenta = 0;
        doc.modifyPalettes(QStringLiteral("Palette"), [&](PaletteList &list) {
            black = list.palettes.first().addSolid(QStringLiteral("Black"), Qt::black);
            gold = list.palettes.first().addSolid(QStringLiteral("Gold"), QColor(235, 190, 25));
            magenta = list.palettes.first().addSolid(QStringLiteral("Magenta"), QColor(210, 40, 175));
        });

        const QRectF leftBox(-70, -30, 50, 60);
        const QRectF rightBox(20, -30, 50, 60);

        // Cel "1" at frame 0 (gold on left), cel "2" held across frames 1..3 (magenta on right),
        // cel "3" held across frames 4..5 (unpainted outlines for both boxes).
        Drawing d1;
        d1.name = QStringLiteral("1");
        d1.layer(ArtLayer::Line).strokes.push_back(makeClosedRect(black, leftBox));
        d1.layer(ArtLayer::Colour).fills.push_back(makeFillRect(gold, leftBox));

        Drawing d2;
        d2.name = QStringLiteral("2");
        d2.layer(ArtLayer::Line).strokes.push_back(makeClosedRect(black, rightBox));
        d2.layer(ArtLayer::Colour).fills.push_back(makeFillRect(magenta, rightBox));

        Drawing d3;
        d3.name = QStringLiteral("3");
        d3.layer(ArtLayer::Line).strokes.push_back(makeClosedRect(black, leftBox));
        d3.layer(ArtLayer::Line).strokes.push_back(makeClosedRect(black, rightBox));

        layer->drawings.clear();
        layer->drawings[d1.name] = d1;
        layer->drawings[d2.name] = d2;
        layer->drawings[d3.name] = d3;
        layer->resizeExposure(12);
        layer->exposure.fill(QString());
        layer->exposure[0] = QStringLiteral("1");
        layer->exposure[1] = QStringLiteral("2");
        layer->exposure[2] = QStringLiteral("2");
        layer->exposure[3] = QStringLiteral("2");
        layer->exposure[4] = QStringLiteral("3");
        layer->exposure[5] = QStringLiteral("3");

        OnionSkinSettings os = doc.onionSkin();
        os.enabled = true;
        os.previous = 2;
        os.next = 0;
        os.byDrawings = true;
        doc.setOnionSkin(os);

        // On frame 4 (cel "3"), byDrawings=true finds cel "2" (distance 1) and cel "1" (distance 2)
        // despite cel "2" being held for 3 frames!
        doc.setCurrentFrame(4);
        doc.setCurrentArtLayer(ArtLayer::Colour);
        const auto sRight = onionskin::sampleFillColor(doc, QPointF(45, 0));
        QVERIFY(sRight.valid);
        QCOMPARE(sRight.id, magenta);
        QCOMPARE(sRight.drawingName, QStringLiteral("2"));

        const auto sLeft = onionskin::sampleFillColor(doc, QPointF(-45, 0));
        QVERIFY(sLeft.valid);
        QCOMPARE(sLeft.id, gold);
        QCOMPARE(sLeft.drawingName, QStringLiteral("1"));

        // Paint cel "3" on frame 4 by picking from onion skins: held frame 5 shares cel "3".
        PaintTool paint(PaintTool::Mode::Paint);
        paint.setContext(&doc, nullptr, nullptr);
        PaintTool::settings().onionSkinColour = true;
        QVERIFY(paint.applyAt(QPointF(45, 0)));
        QVERIFY(paint.applyAt(QPointF(-45, 0)));

        const Drawing *heldF5 = layer->drawingAt(5);
        QVERIFY(heldF5);
        QCOMPARE(heldF5->name, QStringLiteral("3"));
        QCOMPARE(heldF5->layer(ArtLayer::Colour).fills.size(), 2);
        QCOMPARE(heldF5->layer(ArtLayer::Colour).fills[0].color, magenta);
        QCOMPARE(heldF5->layer(ArtLayer::Colour).fills[1].color, gold);
    }

    void selectionLockAndProtectedHandling()
    {
        Document doc;
        doc.setSceneSettings(320, 240, 24, 12, Qt::white);
        Layer *layer = doc.currentLayer();
        QVERIFY(layer);
        layer->artMode[int(ArtLayer::Colour)] = ArtMode::Bitmap;
        doc.clearCells(layer->uid, 0, 11);
        doc.setCurrentArtLayer(ArtLayer::Colour);

        const QColor unswatchedOrange(255, 136, 0);
        const QRect box(-40, -30, 80, 60);
        auto makeTwoBoxes = [&](const QColor &fill) {
            BitmapCanvas bm = makeBitmapRect(box, fill, Qt::black);
            // Vertical black divider at x = 0 (pixel x = 40..41) separates left & right zones.
            const QRgb blk = qPremultiply(QColor(Qt::black).rgba());
            for (int y = 0; y < bm.image.height(); ++y) {
                bm.image.setPixel(39, y, blk);
                bm.image.setPixel(40, y, blk);
            }
            return bm;
        };

        {
            const QString n0 = doc.createDrawing(layer->uid, 0);
            Drawing *d0 = layer->findDrawing(n0);
            QVERIFY(d0);
            const Drawing before = *d0;
            d0->layer(ArtLayer::Colour).bitmap = makeTwoBoxes(unswatchedOrange);
            doc.commitDrawing(layer->uid, d0->name, before, QStringLiteral("f0 orange"));
        }
        {
            const QString n1 = doc.createDrawing(layer->uid, 1);
            Drawing *d1 = layer->findDrawing(n1);
            QVERIFY(d1);
            const Drawing before = *d1;
            d1->layer(ArtLayer::Colour).bitmap = makeTwoBoxes(QColor());
            doc.commitDrawing(layer->uid, d1->name, before, QStringLiteral("f1 empty"));
        }

        doc.setCurrentFrame(1);
        OnionSkinSettings os = doc.onionSkin();
        os.enabled = true;
        os.previous = 1;
        doc.setOnionSkin(os);

        PaintTool paint(PaintTool::Mode::Paint);
        paint.setContext(&doc, nullptr, nullptr);
        PaintTool::settings().onionSkinColour = true;

        // 1. Locked layer: refuses cleanly without adding a swatch or undo step.
        const int swatches0 = doc.scene().palettes.palettes.first().swatches.size();
        const int undo0 = doc.undoStack()->count();
        layer->locked = true;
        QVERIFY(!paint.applyAt(QPointF(-20, 0)));
        QCOMPARE(doc.scene().palettes.palettes.first().swatches.size(), swatches0);
        QCOMPARE(doc.undoStack()->count(), undo0);
        layer->locked = false;

        // 2. Hidden layer: refuses cleanly.
        layer->visible = false;
        QVERIFY(!paint.applyAt(QPointF(-20, 0)));
        QCOMPARE(doc.scene().palettes.palettes.first().swatches.size(), swatches0);
        QCOMPARE(doc.undoStack()->count(), undo0);
        layer->visible = true;

        // 3. lockAlpha on an empty bitmap interior: refuses without creating an orphaned swatch!
        layer->lockAlpha = true;
        QVERIFY(!paint.applyAt(QPointF(-20, 0)));
        QCOMPARE(doc.scene().palettes.palettes.first().swatches.size(), swatches0);
        QCOMPARE(doc.undoStack()->count(), undo0);
        QCOMPARE(sampleBitmap(layer->drawingAt(1)->layer(ArtLayer::Colour).bitmap, QPointF(-20, 0))
                     .alpha(),
            0);
        layer->lockAlpha = false;

        // 4. SelectionMask covering only top half of left box (-40..0, -30..0).
        QPainterPath topLeftSel;
        topLeftSel.addRect(QRectF(-40, -30, 40, 30));
        doc.setSelection(SelectionMask::fromPath(topLeftSel), QStringLiteral("Select Top-Left"));

        // Click completely outside selection in the separate right box (+20, 0):
        // must not paint and must not add an orphaned swatch!
        const int undoBeforeOut = doc.undoStack()->count();
        QVERIFY(!paint.applyAt(QPointF(20, 0)));
        QCOMPARE(doc.scene().palettes.palettes.first().swatches.size(), swatches0);
        QCOMPARE(doc.undoStack()->count(), undoBeforeOut);

        // Click inside left box (-20, -15): fills ONLY the selected top half (-30..0),
        // keeping the unselected bottom half (-20, +15) and right box (+20, 0) transparent!
        QVERIFY(paint.applyAt(QPointF(-20, -15)));
        QCOMPARE(doc.scene().palettes.palettes.first().swatches.size(), swatches0 + 1);
        QCOMPARE(sampleBitmap(layer->drawingAt(1)->layer(ArtLayer::Colour).bitmap, QPointF(-20, -15)),
            unswatchedOrange);
        QCOMPARE(sampleBitmap(layer->drawingAt(1)->layer(ArtLayer::Colour).bitmap, QPointF(-20, 15))
                     .alpha(),
            0);
        QCOMPARE(sampleBitmap(layer->drawingAt(1)->layer(ArtLayer::Colour).bitmap, QPointF(20, 0))
                     .alpha(),
            0);
        doc.clearSelection();

        // 5. Protected vector swatch: PaintTool with onionSkinColour skips protected fill cleanly.
        Layer *vecLayer = doc.addLayer(LayerType::Drawing, QStringLiteral("ProtectedVec"));
        QVERIFY(vecLayer);
        setVectorLayer(vecLayer);
        const Uid vecUid = vecLayer->uid;
        doc.clearCells(vecUid, 0, 11);
        doc.setCurrentLayer(vecUid);
        doc.setCurrentArtLayer(ArtLayer::Colour);

        ColorId black = 0, protGreen = 0;
        doc.modifyPalettes(QStringLiteral("ProtectedPalette"), [&](PaletteList &list) {
            black = list.palettes.first().addSolid(QStringLiteral("Ink"), Qt::black);
            protGreen = list.palettes.first().addSolid(QStringLiteral("ProtGreen"), QColor(40, 180, 60));
            if (Swatch *sw = list.palettes.first().find(protGreen))
                sw->isProtected = true;
        });

        const QRectF pbox(-30, -30, 60, 60);
        const QColor unswatchedPurple(160, 40, 210);
        {
            const QString n0 = doc.createDrawing(vecUid, 0);
            Drawing *d0 = vecLayer->findDrawing(n0);
            QVERIFY(d0);
            const Drawing before = *d0;
            d0->layer(ArtLayer::Colour).bitmap = makeBitmapRect(QRect(-30, -30, 60, 60), unswatchedPurple);
            doc.commitDrawing(vecUid, d0->name, before, QStringLiteral("f0 purple"));
        }
        {
            const QString n1 = doc.createDrawing(vecUid, 1);
            Drawing *d1 = vecLayer->findDrawing(n1);
            QVERIFY(d1);
            const Drawing before = *d1;
            d1->layer(ArtLayer::Line).strokes.push_back(makeClosedRect(black, pbox));
            d1->layer(ArtLayer::Colour).fills.push_back(makeFillRect(protGreen, pbox));
            doc.commitDrawing(vecUid, d1->name, before, QStringLiteral("f1 protected"));
        }

        doc.setCurrentFrame(1);
        const int swatchesBeforeProt = doc.scene().palettes.palettes.first().swatches.size();
        const int undoBeforeProt = doc.undoStack()->count();
        QVERIFY(!paint.applyAt(QPointF(0, 0)));
        QCOMPARE(vecLayer->drawingAt(1)->layer(ArtLayer::Colour).fills.first().color, protGreen);
        QCOMPARE(doc.scene().palettes.palettes.first().swatches.size(), swatchesBeforeProt);
        QCOMPARE(doc.undoStack()->count(), undoBeforeProt);
    }

    void transformedArtAndRegisteredOnionSkin()
    {
        Document doc;
        doc.setSceneSettings(640, 480, 24, 12, Qt::white);

        // Put a parent Peg with translation+rotation above the drawing layer, and animate the layer.
        Layer *peg = doc.addLayer(LayerType::Peg, QStringLiteral("ParentPeg"));
        QVERIFY(peg);
        const Uid pegUid = peg->uid;
        peg->transform.channel(Channel::PosX).setBaseValue(20.0);
        peg->transform.channel(Channel::PosY).setBaseValue(-10.0);
        peg->transform.channel(Channel::Rotation).setBaseValue(15.0);

        Layer *child = doc.addLayer(LayerType::Drawing, QStringLiteral("MovedCel"), pegUid);
        QVERIFY(child);
        setVectorLayer(child);
        const Uid childUid = child->uid;
        doc.clearCells(childUid, 0, 11);
        child->transform.channel(Channel::PosX).setKey(0, 0.0);
        child->transform.channel(Channel::PosX).setKey(1, 140.0);
        child->transform.channel(Channel::ScaleX).setKey(0, 1.0);
        child->transform.channel(Channel::ScaleX).setKey(1, 1.5);
        child->transform.channel(Channel::ScaleY).setKey(0, 1.0);
        child->transform.channel(Channel::ScaleY).setKey(1, 1.5);

        ColorId black = 0, cyan = 0;
        doc.modifyPalettes(QStringLiteral("Palette"), [&](PaletteList &list) {
            black = list.palettes.first().addSolid(QStringLiteral("Black"), Qt::black);
            cyan = list.palettes.first().addSolid(QStringLiteral("Cyan"), QColor(0, 185, 220));
        });

        const QRectF localBox(-25, -25, 50, 50);
        doc.setCurrentLayer(childUid);
        doc.setCurrentArtLayer(ArtLayer::Colour);

        {
            const QString n0 = doc.createDrawing(childUid, 0);
            Drawing *d0 = child->findDrawing(n0);
            QVERIFY(d0);
            const Drawing before = *d0;
            d0->layer(ArtLayer::Line).strokes.push_back(makeClosedRect(black, localBox));
            d0->layer(ArtLayer::Colour).fills.push_back(makeFillRect(cyan, localBox));
            doc.commitDrawing(childUid, d0->name, before, QStringLiteral("f0 moved"));
        }
        {
            const QString n1 = doc.createDrawing(childUid, 1);
            Drawing *d1 = child->findDrawing(n1);
            QVERIFY(d1);
            const Drawing before = *d1;
            d1->layer(ArtLayer::Line).strokes.push_back(makeClosedRect(black, localBox));
            doc.commitDrawing(childUid, d1->name, before, QStringLiteral("f1 moved"));
        }

        doc.setCurrentFrame(1);
        const QPointF f0Center = child->worldTransform(0).map(QPointF(0, 0));
        const QPointF f1Center = child->worldTransform(1).map(QPointF(0, 0));
        QVERIFY(QLineF(f0Center, f1Center).length() > 100.0);

        OnionSkinSettings os = doc.onionSkin();
        os.enabled = true;
        os.previous = 1;
        os.registered = false;
        doc.setOnionSkin(os);

        DropperTool dropper;
        dropper.setContext(&doc, nullptr, nullptr);

        // Unregistered: frame 0 onion skin sits at f0Center, not f1Center.
        QCOMPARE(dropper.sampleOnionSkin(f0Center).id, cyan);
        QVERIFY(!dropper.sampleOnionSkin(f1Center).valid);

        // Registered: frame 0 onion skin aligns to frame 1's transform at f1Center!
        os.registered = true;
        doc.setOnionSkin(os);
        QCOMPARE(dropper.sampleOnionSkin(f1Center).id, cyan);
        QVERIFY(!dropper.sampleOnionSkin(f0Center).valid);

        // PaintTool picks and fills the transformed cel at f1Center in one click!
        PaintTool paint(PaintTool::Mode::Paint);
        paint.setContext(&doc, nullptr, nullptr);
        PaintTool::settings().onionSkinColour = true;
        QVERIFY(paint.applyAt(f1Center));
        QCOMPARE(child->drawingAt(1)->layer(ArtLayer::Colour).fills.size(), 1);
        QCOMPARE(child->drawingAt(1)->layer(ArtLayer::Colour).fills.first().color, cyan);
    }

    void projectReopeningRoundTrip()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.filePath(QStringLiteral("onion_pick.wpro"));

        ColorId pickedSwatchId = 0;
        const QColor coral(242, 95, 76);

        {
            Document doc;
            doc.setSceneSettings(320, 240, 24, 12, Qt::white);
            Layer *layer = doc.currentLayer();
            QVERIFY(layer);
            layer->artMode[int(ArtLayer::Colour)] = ArtMode::Bitmap;
            doc.clearCells(layer->uid, 0, 11);
            doc.setCurrentArtLayer(ArtLayer::Colour);

            const QRect box(-30, -30, 60, 60);
            {
                const QString n0 = doc.createDrawing(layer->uid, 0);
                Drawing *d0 = layer->findDrawing(n0);
                QVERIFY(d0);
                const Drawing before = *d0;
                d0->layer(ArtLayer::Colour).bitmap = makeBitmapRect(box, coral, Qt::black);
                doc.commitDrawing(layer->uid, d0->name, before, QStringLiteral("f0 coral"));
            }
            {
                const QString n1 = doc.createDrawing(layer->uid, 1);
                Drawing *d1 = layer->findDrawing(n1);
                QVERIFY(d1);
                const Drawing before = *d1;
                d1->layer(ArtLayer::Colour).bitmap = makeBitmapRect(box, QColor(), Qt::black);
                doc.commitDrawing(layer->uid, d1->name, before, QStringLiteral("f1 empty"));
                // Hold cel on frame 2 as well.
                doc.exposeDrawing(layer->uid, 1, 2, d1->name);
            }

            doc.setCurrentFrame(1);
            OnionSkinSettings os = doc.onionSkin();
            os.enabled = true;
            os.previous = 1;
            doc.setOnionSkin(os);

            PaintTool paint(PaintTool::Mode::Paint);
            paint.setContext(&doc, nullptr, nullptr);
            PaintTool::settings().onionSkinColour = true;
            QVERIFY(paint.applyAt(QPointF(0, 0)));
            pickedSwatchId = doc.currentColor();
            QVERIFY(pickedSwatchId != 0);

            QString err;
            QVERIFY2(io::saveScene(doc.scene(), path, &err), qPrintable(err));
        }

        // Reopen into a fresh Document and verify palette swatch, bitmap fill, and held cel.
        QString err;
        std::unique_ptr<Scene> loaded = io::loadScene(path, &err);
        QVERIFY2(loaded != nullptr, qPrintable(err));
        Document reopened;
        reopened.resetScene(std::move(loaded), path);

        QCOMPARE(reopened.scene().palettes.colorOf(pickedSwatchId), coral);
        Layer *reopenedLayer = reopened.currentLayer();
        QVERIFY(reopenedLayer);
        const Drawing *f1 = reopenedLayer->drawingAt(1);
        const Drawing *f2 = reopenedLayer->drawingAt(2);
        QVERIFY(f1 && f2);
        QCOMPARE(f1->name, f2->name);
        QCOMPARE(sampleBitmap(f1->layer(ArtLayer::Colour).bitmap, QPointF(0, 0)), coral);
        QCOMPARE(sampleBitmap(f2->layer(ArtLayer::Colour).bitmap, QPointF(0, 0)), coral);
    }
};

QTEST_MAIN(TestOnionSkinFill)
#include "tst_onion_skin_fill.moc"
