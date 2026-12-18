#include "app/CommandRegistry.h"
#include "app/MatchLinesOps.h"
#include "core/CorrectionLayers.h"
#include "core/Document.h"
#include "io/ProjectIO.h"
#include "tools/annotate/NoteArt.h"

#include <QLineF>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QUndoStack>

#include <algorithm>
#include <cmath>

using namespace wp;
using namespace wp::matchlines;

namespace {

VectorStroke makeLine(ColorId c, const QPointF &a, const QPointF &b, double width = 4.0)
{
    return noteart::makeStroke({ a, b }, c, width, false);
}

FillRegion makeFillRect(ColorId c, const QRectF &r)
{
    FillRegion f;
    f.uid = newUid();
    f.color = c;
    f.path.addRect(r);
    return f;
}

BitmapCanvas makeSolidBitmap(const QRect &bounds, const QColor &c)
{
    QImage img(bounds.width(), bounds.height(), QImage::Format_ARGB32_Premultiplied);
    img.fill(c);
    return { img, QPointF(bounds.topLeft()), 1.0 };
}

QColor sampleBitmap(const BitmapCanvas &bm, const QPointF &local)
{
    if (bm.isNull() || bm.scale <= 0.0)
        return {};
    const QPoint px(int(std::floor(bm.toPixel(local).x())), int(std::floor(bm.toPixel(local).y())));
    if (!bm.image.rect().contains(px))
        return {};
    return QColor::fromRgba(qUnpremultiply(bm.image.pixel(px)));
}

} // namespace

class TestMatchLines : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { QStandardPaths::setTestModeEnabled(true); }

    void commandRegistrationAndDefaults()
    {
        const auto cmds = CommandRegistry::commands();
        const auto it = std::find_if(
            cmds.begin(), cmds.end(), [](const CommandInfo &c) { return c.id == "layer.matchLines"; });
        QVERIFY(it != cmds.end());
        QCOMPARE(it->menu, QStringLiteral("Layer/Corrections"));
        QCOMPARE(it->order, 655);

        Document doc;
        Layer *base = doc.currentLayer();
        QVERIFY(base);
        AppContext ctx;
        ctx.doc = &doc;
        // Only one drawing layer -> disabled.
        QVERIFY(!it->enabled(ctx));

        CorrectionInfo info;
        info.author = QStringLiteral("Tanaka");
        info.color = QColor(230, 40, 40);
        Layer *corr = corrections::create(doc, info, QStringLiteral("AD_Fix"));
        QVERIFY(corr);
        QVERIFY(it->enabled(ctx));
        QCOMPARE(defaultSourceLayer(doc), corr->uid);
        QCOMPARE(defaultTargetLayer(doc, corr->uid), base->uid);
    }

    void mergeVectorAndBitmapWithPlacementColoursAndUndo()
    {
        Document doc;
        doc.setSceneSettings(320, 240, 24, 6, Qt::white);
        Layer *target = doc.currentLayer();
        QVERIFY(target);
        target->artMode = { ArtMode::Vector, ArtMode::Vector, ArtMode::Vector, ArtMode::Vector };
        doc.clearCells(target->uid, 0, 5);

        ColorId black = 0, blue = 0, green = 0;
        doc.modifyPalettes(QStringLiteral("Palette"), [&](PaletteList &list) {
            black = list.palettes.first().addSolid(QStringLiteral("Black"), Qt::black);
            blue = list.palettes.first().addSolid(QStringLiteral("Blue"), QColor(30, 90, 220));
            green = list.palettes.first().addSolid(QStringLiteral("Green"), QColor(40, 180, 90));
        });
        doc.setCurrentColor(green);

        const QString tn = doc.createDrawing(target->uid, 0);
        {
            Drawing *td = target->findDrawing(tn);
            QVERIFY(td);
            const Drawing before = *td;
            td->layer(ArtLayer::Line).strokes.push_back(makeLine(black, { -20, 0 }, { 20, 0 }));
            td->layer(ArtLayer::Line).bitmap = makeSolidBitmap(QRect(-20, -20, 40, 40), Qt::blue);
            doc.commitDrawing(target->uid, tn, before, QStringLiteral("base cel"));
        }

        CorrectionInfo ci;
        ci.color = QColor(225, 35, 60); // Not yet in palette!
        Layer *corr = corrections::create(doc, ci, QStringLiteral("DirectorFix"));
        QVERIFY(corr);
        doc.clearCells(corr->uid, 0, 5);
        const QString cn = doc.createDrawing(corr->uid, 0);
        {
            Drawing *cd = corr->findDrawing(cn);
            QVERIFY(cd);
            const Drawing before = *cd;
            cd->layer(ArtLayer::Line).strokes.push_back(makeLine(blue, { 0, -30 }, { 0, 30 }));
            cd->layer(ArtLayer::Colour).fills.push_back(makeFillRect(blue, QRectF(-10, -10, 20, 20)));
            cd->layer(ArtLayer::Line).bitmap
                = makeSolidBitmap(QRect(-10, -10, 50, 20), QColor(20, 200, 40));
            doc.commitDrawing(corr->uid, cn, before, QStringLiteral("corr cel"));
        }

        // 1. Merge Above with CorrectionTint, exclude fills, hide source layer afterwards.
        Options opts;
        opts.sourceLayer = corr->uid;
        opts.targetLayer = target->uid;
        opts.targetArtLayer = ArtLayer::Line;
        opts.scope = Scope::CurrentFrame;
        opts.placement = Placement::Above;
        opts.colourMode = ColourMode::CorrectionTint;
        opts.includeFills = false;
        opts.hideSourceLayer = true;

        const int swatchesBefore = doc.scene().palettes.palettes.first().swatches.size();
        const int undoBefore = doc.undoStack()->count();
        const Result r1 = mergeCorrectionLines(doc, opts);
        QVERIFY2(r1.applied, qPrintable(r1.error));
        QCOMPARE(r1.strokesMerged, 1);
        QCOMPARE(r1.fillsMerged, 0);
        QCOMPARE(r1.bitmapsMerged, 1);
        QCOMPARE(doc.undoStack()->count(), undoBefore + 1);
        QCOMPARE(doc.scene().palettes.palettes.first().swatches.size(), swatchesBefore + 1);
        QVERIFY(!corr->visible);

        const Drawing *after1 = target->findDrawing(tn);
        QVERIFY(after1);
        QCOMPARE(after1->layer(ArtLayer::Line).strokes.size(), 2);
        // Above => original stroke first, merged correction stroke second with tint colour!
        QCOMPARE(after1->layer(ArtLayer::Line).strokes[0].color, black);
        QCOMPARE(doc.scene().palettes.colorOf(after1->layer(ArtLayer::Line).strokes[1].color),
            ci.color);
        QVERIFY(after1->layer(ArtLayer::Line).fills.isEmpty());
        // Above bitmap => overlap at (0, 0) and extension at (30, 0) both show correction tint!
        QCOMPARE(sampleBitmap(after1->layer(ArtLayer::Line).bitmap, QPointF(0, 0)), ci.color);
        QCOMPARE(sampleBitmap(after1->layer(ArtLayer::Line).bitmap, QPointF(30, 0)), ci.color);
        QCOMPARE(sampleBitmap(after1->layer(ArtLayer::Line).bitmap, QPointF(-15, -15)),
            QColor(Qt::blue));

        // Single undo restores target drawing, removes added swatch, and unhides correction layer!
        doc.undoStack()->undo();
        QVERIFY(corr->visible);
        QCOMPARE(doc.scene().palettes.palettes.first().swatches.size(), swatchesBefore);
        QCOMPARE(target->findDrawing(tn)->layer(ArtLayer::Line).strokes.size(), 1);
        QCOMPARE(sampleBitmap(target->findDrawing(tn)->layer(ArtLayer::Line).bitmap, QPointF(0, 0)),
            QColor(Qt::blue));

        // Single redo restores all of it!
        doc.undoStack()->redo();
        QVERIFY(!corr->visible);
        QCOMPARE(doc.scene().palettes.palettes.first().swatches.size(), swatchesBefore + 1);
        QCOMPARE(target->findDrawing(tn)->layer(ArtLayer::Line).strokes.size(), 2);

        // Undo back to clean state and test Placement::Below + CurrentColour + includeFills=true!
        doc.undoStack()->undo();
        opts.placement = Placement::Below;
        opts.colourMode = ColourMode::CurrentColour;
        opts.includeFills = true;
        opts.hideSourceLayer = false;

        const Result r2 = mergeCorrectionLines(doc, opts);
        QVERIFY2(r2.applied, qPrintable(r2.error));
        QCOMPARE(r2.fillsMerged, 1);
        const Drawing *after2 = target->findDrawing(tn);
        QCOMPARE(after2->layer(ArtLayer::Line).strokes.size(), 2);
        // Below => merged stroke prepended at index 0 with current colour (green)!
        QCOMPARE(after2->layer(ArtLayer::Line).strokes[0].color, green);
        QCOMPARE(after2->layer(ArtLayer::Line).strokes[1].color, black);
        QCOMPARE(after2->layer(ArtLayer::Line).fills.size(), 1);
        QCOMPARE(after2->layer(ArtLayer::Line).fills[0].color, green);
        // Below bitmap => original blue stays on top at (0, 0), while green extends at (30, 0)!
        QCOMPARE(sampleBitmap(after2->layer(ArtLayer::Line).bitmap, QPointF(0, 0)), QColor(Qt::blue));
        QCOMPARE(sampleBitmap(after2->layer(ArtLayer::Line).bitmap, QPointF(30, 0)),
            QColor(40, 180, 90));
    }

    void heldCelsUniformAndSplit()
    {
        Document doc;
        doc.setSceneSettings(320, 240, 24, 6, Qt::white);
        Layer *target = doc.currentLayer();
        QVERIFY(target);
        target->artMode = { ArtMode::Vector, ArtMode::Vector, ArtMode::Vector, ArtMode::Vector };

        ColorId black = 0, red = 0, cyan = 0;
        doc.modifyPalettes(QStringLiteral("Palette"), [&](PaletteList &list) {
            black = list.palettes.first().addSolid(QStringLiteral("Black"), Qt::black);
            red = list.palettes.first().addSolid(QStringLiteral("Red"), QColor(220, 30, 40));
            cyan = list.palettes.first().addSolid(QStringLiteral("Cyan"), QColor(20, 180, 220));
        });

        // Target cel "1" held across frames 0..3.
        Drawing base;
        base.name = QStringLiteral("1");
        base.layer(ArtLayer::Line).strokes.push_back(makeLine(black, { -30, 0 }, { 30, 0 }));
        target->drawings.clear();
        target->drawings[base.name] = base;
        target->resizeExposure(6);
        target->exposure.fill(QString());
        for (int f = 0; f < 4; ++f)
            target->exposure[f] = QStringLiteral("1");

        CorrectionInfo ci;
        ci.color = QColor(220, 30, 40);
        Layer *corr = corrections::create(doc, ci, QStringLiteral("Corr"));
        QVERIFY(corr);
        Drawing c1;
        c1.name = QStringLiteral("c1");
        c1.layer(ArtLayer::Line).strokes.push_back(makeLine(red, { 0, -20 }, { 0, 20 }));
        Drawing c2;
        c2.name = QStringLiteral("c2");
        c2.layer(ArtLayer::Line).strokes.push_back(makeLine(cyan, { -15, -15 }, { 15, 15 }));
        corr->drawings.clear();
        corr->drawings[c1.name] = c1;
        corr->drawings[c2.name] = c2;
        corr->resizeExposure(6);
        corr->exposure.fill(QString());

        // Case A: partial hold — c1 exposed on frames 1 and 2 only -> split held cel!
        corr->exposure[1] = QStringLiteral("c1");
        corr->exposure[2] = QStringLiteral("c1");

        Options opts;
        opts.sourceLayer = corr->uid;
        opts.targetLayer = target->uid;
        opts.scope = Scope::AllFrames;
        opts.splitHeldCels = true;

        const Result ra = mergeCorrectionLines(doc, opts);
        QVERIFY2(ra.applied, qPrintable(ra.error));
        QCOMPARE(ra.framesProcessed, 2);
        QCOMPARE(ra.drawingsUpdated, 1);
        QCOMPARE(ra.heldCelsSplit, 1);
        // Untouched frames 0 and 3 still expose pristine "1" (1 stroke).
        QCOMPARE(target->exposure[0], QStringLiteral("1"));
        QCOMPARE(target->exposure[3], QStringLiteral("1"));
        QCOMPARE(target->findDrawing(QStringLiteral("1"))->layer(ArtLayer::Line).strokes.size(), 1);
        // Frames 1 and 2 share ONE split cel with 2 strokes!
        QCOMPARE(target->exposure[1], target->exposure[2]);
        QVERIFY(target->exposure[1] != QStringLiteral("1"));
        QCOMPARE(target->drawingAt(1)->layer(ArtLayer::Line).strokes.size(), 2);

        // Undo deletes the split cel and restores uniform exposure {"1","1","1","1"}.
        doc.undoStack()->undo();
        for (int f = 0; f < 4; ++f)
            QCOMPARE(target->exposure[f], QStringLiteral("1"));
        QCOMPARE(int(target->drawings.size()), 1);

        // Case B: uniform hold — c1 on ALL frames 0..3 -> merges ONCE in place without splitting!
        for (int f = 0; f < 4; ++f)
            corr->exposure[f] = QStringLiteral("c1");
        const Result rb = mergeCorrectionLines(doc, opts);
        QVERIFY2(rb.applied, qPrintable(rb.error));
        QCOMPARE(rb.heldCelsSplit, 0);
        QCOMPARE(rb.drawingsUpdated, 1);
        QCOMPARE(int(target->drawings.size()), 1);
        QCOMPARE(target->findDrawing(QStringLiteral("1"))->layer(ArtLayer::Line).strokes.size(), 2);

        // Undo back, then Case C: varying corrections (c1 on f0, c2 on f1..2, blank on f3).
        doc.undoStack()->undo();
        corr->exposure.fill(QString());
        corr->exposure[0] = QStringLiteral("c1");
        corr->exposure[1] = QStringLiteral("c2");
        corr->exposure[2] = QStringLiteral("c2");
        const Result rc = mergeCorrectionLines(doc, opts);
        QVERIFY2(rc.applied, qPrintable(rc.error));
        QCOMPARE(rc.heldCelsSplit, 2);
        QCOMPARE(target->exposure[3], QStringLiteral("1"));
        QCOMPARE(target->drawingAt(3)->layer(ArtLayer::Line).strokes.size(), 1);
        QVERIFY(target->exposure[0] != target->exposure[1]);
        QCOMPARE(target->exposure[1], target->exposure[2]);
        QCOMPARE(target->drawingAt(0)->layer(ArtLayer::Line).strokes[1].color, red);
        QCOMPARE(target->drawingAt(1)->layer(ArtLayer::Line).strokes[1].color, cyan);
    }

    void selectionLockAndAlphaLockHandling()
    {
        Document doc;
        doc.setSceneSettings(320, 240, 24, 6, Qt::white);
        Layer *target = doc.currentLayer();
        QVERIFY(target);
        doc.clearCells(target->uid, 0, 5);

        ColorId black = 0, red = 0;
        doc.modifyPalettes(QStringLiteral("Palette"), [&](PaletteList &list) {
            black = list.palettes.first().addSolid(QStringLiteral("Black"), Qt::black);
            red = list.palettes.first().addSolid(QStringLiteral("Red"), QColor(230, 40, 40));
        });

        const QString tn = doc.createDrawing(target->uid, 0);
        {
            Drawing *td = target->findDrawing(tn);
            QVERIFY(td);
            const Drawing before = *td;
            td->layer(ArtLayer::Line).bitmap = makeSolidBitmap(QRect(-20, -20, 20, 40), Qt::blue);
            doc.commitDrawing(target->uid, tn, before, QStringLiteral("left blue"));
        }

        CorrectionInfo ci;
        ci.color = QColor(230, 40, 40);
        Layer *corr = corrections::create(doc, ci, QStringLiteral("Corr"));
        QVERIFY(corr);
        doc.clearCells(corr->uid, 0, 5);
        const QString cn = doc.createDrawing(corr->uid, 0);
        {
            Drawing *cd = corr->findDrawing(cn);
            QVERIFY(cd);
            const Drawing before = *cd;
            // A clipped text outline must lose its source, an intact one must keep it.
            for (const QRectF &bounds : { QRectF(-10, -5, 20, 10), QRectF(-30, -5, 8, 10) }) {
                FillRegion label;
                label.uid = newUid();
                label.color = red;
                label.path.addRect(bounds);
                label.textSource["text"] = QStringLiteral("label");
                cd->layer(ArtLayer::Line).fills.push_back(label);
            }
            // Stroke spans x = -40..+40; bitmap spans x = -20..+20.
            cd->layer(ArtLayer::Line).strokes.push_back(makeLine(red, { -40, 0 }, { 40, 0 }));
            cd->layer(ArtLayer::Line).bitmap = makeSolidBitmap(QRect(-20, -20, 40, 40), ci.color);
            doc.commitDrawing(corr->uid, cn, before, QStringLiteral("corr span"));
        }

        Options opts;
        opts.sourceLayer = corr->uid;
        opts.targetLayer = target->uid;
        opts.scope = Scope::CurrentFrame;
        const int undo0 = doc.undoStack()->count();

        // 1. Locked target refused.
        target->locked = true;
        QVERIFY(!mergeCorrectionLines(doc, opts).applied);
        QCOMPARE(doc.undoStack()->count(), undo0);
        target->locked = false;

        // 2. Hidden target refused.
        target->visible = false;
        QVERIFY(!mergeCorrectionLines(doc, opts).applied);
        QCOMPARE(doc.undoStack()->count(), undo0);
        target->visible = true;

        // 3. File-linked target refused.
        target->fileSource = QStringLiteral("/tmp/linked.png");
        QVERIFY(!mergeCorrectionLines(doc, opts).applied);
        QCOMPARE(doc.undoStack()->count(), undo0);
        target->fileSource.clear();

        // 4. Locked target sub-layer refused.
        const Uid subUid
            = doc.addSubLayer(target->uid, QStringLiteral("InkSub"), SubLayerDef::Role::Normal,
                ArtLayer::Line, ArtMode::Vector);
        doc.modifySubLayer(target->uid, subUid, QStringLiteral("LockSub"),
            [](SubLayerDef &s) { s.locked = true; });
        opts.targetSubLayer = subUid;
        QVERIFY(!mergeCorrectionLines(doc, opts).applied);
        opts.targetSubLayer = 0;

        // 5. lockAlpha keeps transparent target pixels transparent while updating opaque pixels.
        target->lockAlpha = true;
        const Result rAlpha = mergeCorrectionLines(doc, opts);
        QVERIFY2(rAlpha.applied, qPrintable(rAlpha.error));
        const BitmapCanvas &bmAlpha = target->findDrawing(tn)->layer(ArtLayer::Line).bitmap;
        // Left side (-10, 0) was opaque blue -> now red; right side (+10, 0) was transparent -> stays transparent!
        QCOMPARE(sampleBitmap(bmAlpha, QPointF(-10, 0)), ci.color);
        QCOMPARE(sampleBitmap(bmAlpha, QPointF(10, 0)).alpha(), 0);
        doc.undoStack()->undo();
        target->lockAlpha = false;

        // 6. SelectionMask completely outside correction -> refuses cleanly (no undo step).
        QPainterPath farSel;
        farSel.addRect(QRectF(100, 100, 30, 30));
        doc.setSelection(SelectionMask::fromPath(farSel), QStringLiteral("FarSel"));
        const int undoBeforeFar = doc.undoStack()->count();
        QVERIFY(!mergeCorrectionLines(doc, opts).applied);
        QCOMPARE(doc.undoStack()->count(), undoBeforeFar);

        // 7. SelectionMask covering only x = [-40, 0] clips BOTH vector stroke and bitmap!
        QPainterPath leftSel;
        leftSel.addRect(QRectF(-40, -30, 40, 60));
        doc.setSelection(SelectionMask::fromPath(leftSel), QStringLiteral("LeftSel"));
        opts.includeFills = true;
        const Result rSel = mergeCorrectionLines(doc, opts);
        QVERIFY2(rSel.applied, qPrintable(rSel.error));
        const Drawing *afterSel = target->findDrawing(tn);
        QVERIFY(afterSel);
        const auto &labels = afterSel->layer(ArtLayer::Line).fills;
        QCOMPARE(labels.size(), 2);
        QVERIFY(labels.first().textSource.isEmpty());
        QVERIFY(labels.first().path.boundingRect().right() <= 1.);
        QCOMPARE(labels.last().textSource.value("text").toString(), QStringLiteral("label"));
        QVERIFY(!afterSel->layer(ArtLayer::Line).strokes.isEmpty());
        for (const VectorStroke &s : afterSel->layer(ArtLayer::Line).strokes) {
            for (const StrokePoint &pt : s.points)
                QVERIFY2(pt.pos.x() <= 1.0, qPrintable(QString::number(pt.pos.x())));
        }
        QCOMPARE(sampleBitmap(afterSel->layer(ArtLayer::Line).bitmap, QPointF(-10, 0)), ci.color);
        QCOMPARE(sampleBitmap(afterSel->layer(ArtLayer::Line).bitmap, QPointF(10, 0)).alpha(), 0);
        doc.clearSelection();
    }

    void transformedArtAcrossParentPegs()
    {
        Document doc;
        doc.setSceneSettings(640, 480, 24, 6, Qt::white);

        // Target cel under a rotated/translated Peg and its own animated scale/offset.
        Layer *dstPeg = doc.addLayer(LayerType::Peg, QStringLiteral("DstPeg"));
        QVERIFY(dstPeg);
        dstPeg->transform.channel(Channel::PosX).setBaseValue(40.0);
        dstPeg->transform.channel(Channel::PosY).setBaseValue(-20.0);
        dstPeg->transform.channel(Channel::Rotation).setBaseValue(25.0);

        Layer *target = doc.addLayer(LayerType::Drawing, QStringLiteral("TargetCel"), dstPeg->uid);
        QVERIFY(target);
        target->artMode = { ArtMode::Vector, ArtMode::Vector, ArtMode::Vector, ArtMode::Vector };
        target->transform.channel(Channel::PosX).setKey(0, 10.0);
        target->transform.channel(Channel::PosX).setKey(1, 70.0); // animated shift!
        target->transform.channel(Channel::ScaleX).setBaseValue(1.5);
        target->transform.channel(Channel::ScaleY).setBaseValue(1.5);

        // Source correction layer with its own distinct translation/rotation/scale.
        Layer *corr = doc.addLayer(LayerType::Drawing, QStringLiteral("CorrPass"));
        QVERIFY(corr);
        corr->correction = CorrectionInfo {};
        corr->transform.channel(Channel::PosX).setBaseValue(-30.0);
        corr->transform.channel(Channel::PosY).setBaseValue(45.0);
        corr->transform.channel(Channel::Rotation).setBaseValue(-18.0);
        corr->transform.channel(Channel::ScaleX).setBaseValue(0.8);
        corr->transform.channel(Channel::ScaleY).setBaseValue(0.8);

        ColorId red = 0;
        doc.modifyPalettes(QStringLiteral("Palette"), [&](PaletteList &list) {
            red = list.palettes.first().addSolid(QStringLiteral("Red"), QColor(220, 40, 40));
        });

        // Hold target cel "1" across frames 0..1; hold correction "c1" across frames 0..1.
        Drawing td;
        td.name = QStringLiteral("1");
        target->drawings.clear();
        target->drawings[td.name] = td;
        target->resizeExposure(6);
        target->exposure.fill(QString());
        target->exposure[0] = QStringLiteral("1");
        target->exposure[1] = QStringLiteral("1");

        const QPointF pA(-15, -10);
        const QPointF pB(25, 20);
        Drawing cd;
        cd.name = QStringLiteral("c1");
        cd.layer(ArtLayer::Line).strokes.push_back(makeLine(red, pA, pB, 4.0));
        cd.layer(ArtLayer::Line).bitmap = makeSolidBitmap(QRect(-10, -10, 20, 20), QColor(220, 40, 40));
        corr->drawings.clear();
        corr->drawings[cd.name] = cd;
        corr->resizeExposure(6);
        corr->exposure.fill(QString());
        corr->exposure[0] = QStringLiteral("c1");
        corr->exposure[1] = QStringLiteral("c1");

        Options opts;
        opts.sourceLayer = corr->uid;
        opts.targetLayer = target->uid;
        opts.scope = Scope::AllFrames;
        opts.splitHeldCels = true;

        const Result r = mergeCorrectionLines(doc, opts);
        QVERIFY2(r.applied, qPrintable(r.error));
        // Because target's transform changed between frame 0 and frame 1, the held
        // target cel MUST split so each frame aligns exactly in stage space!
        QCOMPARE(r.heldCelsSplit, 2);
        QVERIFY(target->exposure[0] != target->exposure[1]);

        for (int f : { 0, 1 }) {
            const Drawing *merged = target->drawingAt(f);
            QVERIFY(merged);
            QCOMPARE(merged->layer(ArtLayer::Line).strokes.size(), 1);
            const VectorStroke &ms = merged->layer(ArtLayer::Line).strokes.first();
            const QTransform srcW = corr->worldTransform(f);
            const QTransform dstW = target->worldTransform(f);
            const QPointF expectedA = srcW.map(pA);
            const QPointF expectedB = srcW.map(pB);
            const QPointF actualA = dstW.map(ms.points.first().pos);
            const QPointF actualB = dstW.map(ms.points.last().pos);
            QVERIFY(QLineF(expectedA, actualA).length() < 0.05);
            QVERIFY(QLineF(expectedB, actualB).length() < 0.05);

            // Check bitmap center alignment too!
            const QPointF expectedCenter = srcW.map(QPointF(0, 0));
            const QPointF dstLocalCenter = dstW.inverted().map(expectedCenter);
            QCOMPARE(sampleBitmap(merged->layer(ArtLayer::Line).bitmap, dstLocalCenter),
                QColor(220, 40, 40));
        }
    }

    void projectReopeningRoundTrip()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.filePath(QStringLiteral("match_lines.wpro"));
        const QColor corrTint(240, 65, 95);
        Uid targetUid = 0;
        Uid corrUid = 0;
        QString splitCelName;

        {
            Document doc;
            doc.setSceneSettings(320, 240, 24, 6, Qt::white);
            Layer *target = doc.currentLayer();
            QVERIFY(target);
            targetUid = target->uid;

            Drawing base;
            base.name = QStringLiteral("1");
            target->drawings.clear();
            target->drawings[base.name] = base;
            target->resizeExposure(6);
            target->exposure.fill(QString());
            target->exposure[0] = QStringLiteral("1");
            target->exposure[1] = QStringLiteral("1");

            CorrectionInfo ci;
            ci.color = corrTint;
            Layer *corr = corrections::create(doc, ci, QStringLiteral("RoundTripFix"));
            QVERIFY(corr);
            corrUid = corr->uid;
            Drawing cd;
            cd.name = QStringLiteral("c1");
            cd.layer(ArtLayer::Line).strokes.push_back(makeLine(doc.currentColor(), { -20, -20 }, { 20, 20 }));
            cd.layer(ArtLayer::Line).bitmap = makeSolidBitmap(QRect(-8, -8, 16, 16), Qt::black);
            corr->drawings.clear();
            corr->drawings[cd.name] = cd;
            corr->resizeExposure(6);
            corr->exposure.fill(QString());
            corr->exposure[1] = QStringLiteral("c1");

            Options opts;
            opts.sourceLayer = corrUid;
            opts.targetLayer = targetUid;
            opts.scope = Scope::AllFrames;
            opts.colourMode = ColourMode::CorrectionTint;
            opts.splitHeldCels = true;
            opts.hideSourceLayer = true;

            const Result r = mergeCorrectionLines(doc, opts);
            QVERIFY2(r.applied, qPrintable(r.error));
            splitCelName = target->exposure[1];
            QVERIFY(splitCelName != QStringLiteral("1"));

            QString err;
            QVERIFY2(io::saveScene(doc.scene(), path, &err), qPrintable(err));
        }

        QString err;
        std::unique_ptr<Scene> loaded = io::loadScene(path, &err);
        QVERIFY2(loaded != nullptr, qPrintable(err));
        Document reopened;
        reopened.resetScene(std::move(loaded), path);

        const Layer *t = reopened.layer(targetUid);
        const Layer *c = reopened.layer(corrUid);
        QVERIFY(t && c);
        QVERIFY(!c->visible);
        QCOMPARE(t->exposure[0], QStringLiteral("1"));
        QCOMPARE(t->exposure[1], splitCelName);
        QVERIFY(t->drawingAt(0)->layer(ArtLayer::Line).strokes.isEmpty());
        const Drawing *f1 = t->drawingAt(1);
        QVERIFY(f1);
        QCOMPARE(f1->layer(ArtLayer::Line).strokes.size(), 1);
        QCOMPARE(reopened.scene().palettes.colorOf(f1->layer(ArtLayer::Line).strokes.first().color),
            corrTint);
        QCOMPARE(sampleBitmap(f1->layer(ArtLayer::Line).bitmap, QPointF(0, 0)), corrTint);
    }
};

QTEST_MAIN(TestMatchLines)
#include "tst_match_lines.moc"
