#include "app/CommandRegistry.h"
#include "core/Document.h"
#include "io/ProjectIO.h"
#include "render/Renderer.h"
#include "tools/ToolManager.h"
#include "tools/inkpaint/ColorizeMaskOps.h"
#include "tools/inkpaint/ColorizeMaskTool.h"

#include <QFile>
#include <QPainter>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QUndoStack>

#include <algorithm>
#include <cmath>

using namespace wp;
using namespace wp::colorizemask;

namespace {

void fillRectPixels(QImage &img, const QRect &r, const QColor &c)
{
    const QRgb pm = qPremultiply(c.rgba());
    const QRect clamped = r.intersected(img.rect());
    for (int y = clamped.top(); y <= clamped.bottom(); ++y) {
        QRgb *row = reinterpret_cast<QRgb *>(img.scanLine(y));
        for (int x = clamped.left(); x <= clamped.right(); ++x)
            row[x] = pm;
    }
}

QColor sampleBitmap(const BitmapCanvas &bm, const QPointF &local)
{
    if (bm.isNull() || bm.scale <= 0.0)
        return QColor(0, 0, 0, 0);
    const QPoint px(
        int(std::floor(bm.toPixel(local).x())), int(std::floor(bm.toPixel(local).y())));
    if (!bm.image.rect().contains(px))
        return QColor(0, 0, 0, 0);
    return QColor::fromRgba(qUnpremultiply(bm.image.pixel(px)));
}

// Builds a rough 120x80 bitmap line drawing centered at (0,0) with:
// - Outer border at (-50..50, -30..30) with a 6px gap on the top edge (x=-3..+2)
// - Center rough wall at x=0 with a 6px gap at y=-3..+2
// - Inner small box (cutout hole) inside the right room at (15..35, -10..10)
BitmapCanvas makeRoughTwoRoomLines()
{
    QImage img(120, 80, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    const QColor ink(20, 20, 25, 220); // slightly soft rough ink
    const QColor edge(20, 20, 25, 95); // anti-aliased rough fringe

    // Coordinate mapping: local (-60,-40) -> pixel (0,0)
    auto pxRect = [&](int lx, int ly, int lw, int lh, const QColor &c) {
        fillRectPixels(img, QRect(lx + 60, ly + 40, lw, lh), c);
    };

    // Outer box: (-50..50, -30..30), 3px thick with a 6px gap on top (-3..+2)
    pxRect(-50, -30, 47, 3, ink); // top-left
    pxRect(3, -30, 47, 3, ink); // top-right (6px gap at -3..+2!)
    pxRect(-50, 27, 100, 3, ink); // bottom
    pxRect(-50, -30, 3, 60, ink); // left
    pxRect(47, -30, 3, 60, ink); // right
    // Soft anti-aliased fringe along inner left wall
    pxRect(-47, -27, 1, 54, edge);

    // Center dividing wall at x = -1..+1 with a 6px gap at y = -3..+2
    pxRect(-1, -27, 3, 24, ink);
    pxRect(-1, 3, 3, 24, ink);

    // Small closed hole inside right room at (16..34, -10..10)
    pxRect(16, -10, 18, 2, ink);
    pxRect(16, 8, 18, 2, ink);
    pxRect(16, -10, 2, 20, ink);
    pxRect(32, -10, 2, 20, ink);

    return { img, QPointF(-60, -40), 1.0 };
}

} // namespace

class TestColorizeMask : public QObject {
    Q_OBJECT

private:
    static void resetSettings() { ColorizeMaskTool::settings() = {}; }

private slots:
    void initTestCase() { QStandardPaths::setTestModeEnabled(true); }

    void cleanup() { resetSettings(); }

    void registrationIconsAndSettings()
    {
        Document doc;
        ToolManager tools(&doc, nullptr);
        Tool *t = tools.tool(QStringLiteral("colorize-mask"));
        QVERIFY(t);
        QCOMPARE(t->category(), Tool::Category::InkPaint);
        QCOMPARE(t->order(), 52);
        QVERIFY(t->hasBrushSize());
        QVERIFY(QFile::exists(QStringLiteral(":/icons/%1.svg").arg(t->iconName())));
        QVERIFY(QFile::exists(QStringLiteral(":/icons/%1-active.svg").arg(t->iconName())));

        const auto cmds = CommandRegistry::commands();
        auto findCmd = [&](const char *id) {
            return std::find_if(cmds.begin(), cmds.end(),
                [id](const CommandInfo &c) { return c.id == QLatin1String(id); });
        };
        const auto cCreate = findCmd("drawing.colorizeMask.create");
        const auto cUpdate = findCmd("drawing.colorizeMask.update");
        const auto cToggle = findCmd("drawing.colorizeMask.toggleStrokes");
        const auto cBake = findCmd("drawing.colorizeMask.bake");
        QVERIFY(cCreate != cmds.end());
        QVERIFY(cUpdate != cmds.end());
        QVERIFY(cToggle != cmds.end());
        QVERIFY(cBake != cmds.end());
        QCOMPARE(cCreate->menu, QStringLiteral("Drawing/Colorize Mask"));
        QCOMPARE(cCreate->order, 730);
        QCOMPARE(cUpdate->order, 731);
        QCOMPARE(cToggle->order, 732);
        QCOMPARE(cBake->order, 733);

        AppContext ctx;
        ctx.doc = &doc;
        ctx.tools = &tools;
        QVERIFY(cCreate->enabled(ctx));
        QVERIFY(!cUpdate->enabled(ctx));
        cCreate->run(ctx);
        QCOMPARE(tools.currentTool(), t);
        QVERIFY(cUpdate->enabled(ctx));
        QVERIFY(cToggle->checked(ctx));
        cToggle->run(ctx);
        QVERIFY(!cToggle->checked(ctx));

        // Settings round-trip.
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        {
            QSettings qs(dir.filePath(QStringLiteral("cm.ini")), QSettings::IniFormat);
            ColorizeMaskTool::settings().brushSize = 22.0;
            ColorizeMaskTool::settings().autoUpdate = true;
            ColorizeMaskTool::settings().solver.gapClose = 7;
            ColorizeMaskTool::settings().solver.edgeGrow = 2;
            t->saveSettings(qs);
            ColorizeMaskTool::settings() = {};
            t->loadSettings(qs);
            QCOMPARE(ColorizeMaskTool::settings().brushSize, 22.0);
            QVERIFY(ColorizeMaskTool::settings().autoUpdate);
            QCOMPARE(ColorizeMaskTool::settings().solver.gapClose, 7);
            QCOMPARE(ColorizeMaskTool::settings().solver.edgeGrow, 2);
        }
    }

    void roughGappyLinesMultiColourTransparentOutputAndBake()
    {
        Document doc;
        doc.setSceneSettings(320, 240, 24, 6, Qt::white);
        Layer *layer = doc.currentLayer();
        QVERIFY(layer);
        doc.clearCells(layer->uid, 0, 5);

        ColorId skin = 0, jacket = 0, brightKey = 0;
        doc.modifyPalettes(QStringLiteral("Palette"), [&](PaletteList &list) {
            skin = list.palettes.first().addSolid(QStringLiteral("Skin"), QColor(242, 200, 168));
            jacket = list.palettes.first().addSolid(QStringLiteral("Jacket"), QColor(42, 110, 215));
            brightKey = list.palettes.first().addSolid(QStringLiteral("MagentaKey"), QColor(255, 0, 255));
        });

        const QString dn = doc.createDrawing(layer->uid, 0);
        {
            Drawing *d = layer->findDrawing(dn);
            QVERIFY(d);
            const Drawing before = *d;
            d->layer(ArtLayer::Line).bitmap = makeRoughTwoRoomLines();
            doc.commitDrawing(layer->uid, dn, before, QStringLiteral("rough lines"));
        }

        ColorizeMaskTool tool;
        tool.setContext(&doc, nullptr, nullptr);
        ColorizeMaskTool::settings().brushSize = 6.0;
        ColorizeMaskTool::settings().solver.gapClose = 4; // closes 6px gaps (2*4 = 8px!)
        ColorizeMaskTool::settings().solver.edgeGrow = 1;

        // Paint skin scribble in left room, jacket blue in right room, transparent in inner hole.
        doc.setCurrentColor(skin);
        QVERIFY(tool.addKeyStroke({ { -35, -10 }, { -18, 10 } }, false));
        doc.setCurrentColor(jacket);
        QVERIFY(tool.addKeyStroke({ { 8, -18 }, { 40, 18 } }, false));
        QVERIFY(tool.addKeyStroke({ { 23, 0 }, { 27, 0 } }, true)); // transparent cutout

        const Uid maskUid = findMaskSubLayer(*layer);
        QVERIFY(maskUid != 0);
        QCOMPARE(layer->subLayer(maskUid)->role, SubLayerDef::Role::ColorizeMask);

        const int undoBeforeUpdate = doc.undoStack()->count();
        QVERIFY(tool.updateFlats());
        QCOMPARE(doc.undoStack()->count(), undoBeforeUpdate + 1);

        const Drawing *d = layer->findDrawing(dn);
        QVERIFY(d);
        const BitmapCanvas &flats = d->layer(ArtLayer::Colour).bitmap;
        QVERIFY(!flats.isNull());

        // Left room = skin; right room = jacket; neither leaked through 6px gaps!
        QCOMPARE(sampleBitmap(flats, QPointF(-25, 0)), QColor(242, 200, 168));
        QCOMPARE(sampleBitmap(flats, QPointF(10, 0)), QColor(42, 110, 215));
        QCOMPARE(sampleBitmap(flats, QPointF(42, 0)), QColor(42, 110, 215));
        // Inner cutout hole stays transparent!
        QCOMPARE(sampleBitmap(flats, QPointF(25, 0)).alpha(), 0);
        // Exterior outside the outer 6px gap stays transparent automatically!
        QCOMPARE(sampleBitmap(flats, QPointF(0, -36)).alpha(), 0);
        QCOMPARE(sampleBitmap(flats, QPointF(-56, 0)).alpha(), 0);
        // Flat tucks cleanly under the anti-aliased fringe at (-47, 0) (zero halo)!
        QCOMPARE(sampleBitmap(flats, QPointF(-47, 0)), QColor(242, 200, 168));

        // Verify Renderer excludes ColorizeMask key strokes from output renders (output=true),
        // while still showing them in editor canvas renders (output=false)!
        doc.setCurrentColor(brightKey);
        QVERIFY(tool.addKeyStroke({ { -40, 18 }, { -35, 18 } }, false)); // bright magenta key stroke on left room
        auto renderCelAt = [&](bool output) {
            QImage out(140, 100, QImage::Format_ARGB32_Premultiplied);
            out.fill(Qt::transparent);
            QPainter p(&out);
            p.translate(70, 50);
            DrawingStyle st;
            Renderer::drawCel(p, *layer, *layer->findDrawing(dn), doc.scene().palettes, st, output);
            return out.pixelColor(70 - 38, 50 + 18);
        };
        QCOMPARE(renderCelAt(true), QColor(242, 200, 168)); // output sees flat skin, NOT magenta key stroke!
        const QColor editPx = renderCelAt(false);
        QVERIFY(editPx.red() >= 245 && editPx.green() <= 45 && editPx.blue() >= 235); // 0.85-opacity magenta key stroke visible in editor!

        // Erase only the bright magenta key stroke and verify the skin key stroke remains intact.
        QVERIFY(tool.eraseKeyStrokes({ { -40, 18 }, { -35, 18 } }));
        QCOMPARE(renderCelAt(false), QColor(242, 200, 168));

        // Bake & remove mask in ONE undo step: flats remain, ColorizeMask sub-layer removed.
        const int undoBeforeBake = doc.undoStack()->count();
        QVERIFY(tool.bakeMask());
        QCOMPARE(doc.undoStack()->count(), undoBeforeBake + 1);
        QCOMPARE(findMaskSubLayer(*layer), Uid(0));
        QCOMPARE(sampleBitmap(layer->findDrawing(dn)->layer(ArtLayer::Colour).bitmap, QPointF(-25, 0)),
            QColor(242, 200, 168));

        // Single undo restores the ColorizeMask sub-layer AND its editable key strokes!
        doc.undoStack()->undo();
        QCOMPARE(findMaskSubLayer(*layer), maskUid);
        QVERIFY(layer->findDrawing(dn)->subArt.count(maskUid) == 1);
        QVERIFY(!layer->findDrawing(dn)->subArt.at(maskUid).strokes.isEmpty());
    }

    void opaquePaperAndRoughSubLayerBarriers()
    {
        Document doc;
        doc.setSceneSettings(320, 240, 24, 6, Qt::white);
        Layer *layer = doc.currentLayer();
        QVERIFY(layer);
        doc.clearCells(layer->uid, 0, 5);

        ColorId red = 0, green = 0;
        doc.modifyPalettes(QStringLiteral("Palette"), [&](PaletteList &list) {
            red = list.palettes.first().addSolid(QStringLiteral("Red"), QColor(220, 50, 50));
            green = list.palettes.first().addSolid(QStringLiteral("Green"), QColor(50, 185, 90));
        });

        // 1. Opaque white paper with dark scanned pencil rectangle on ArtLayer::Line.
        const QString dPaper = doc.createDrawing(layer->uid, 0);
        {
            Drawing *d = layer->findDrawing(dPaper);
            QVERIFY(d);
            const Drawing before = *d;
            QImage scan(80, 60, QImage::Format_ARGB32_Premultiplied);
            scan.fill(Qt::white);
            fillRectPixels(scan, QRect(15, 10, 50, 3), QColor(30, 30, 30));
            fillRectPixels(scan, QRect(15, 47, 50, 3), QColor(30, 30, 30));
            fillRectPixels(scan, QRect(15, 10, 3, 40), QColor(30, 30, 30));
            fillRectPixels(scan, QRect(62, 10, 3, 40), QColor(30, 30, 30));
            d->layer(ArtLayer::Line).bitmap = { scan, QPointF(-40, -30), 1.0 };
            doc.commitDrawing(layer->uid, dPaper, before, QStringLiteral("paper scan"));
        }

        ColorizeMaskTool tool;
        tool.setContext(&doc, nullptr, nullptr);
        ColorizeMaskTool::settings().autoUpdate = true; // tests auto-update single macro!
        doc.setCurrentColor(red);
        const int undoBeforeAuto = doc.undoStack()->count();
        QVERIFY(tool.addKeyStroke({ { -5, 0 }, { 5, 0 } }, false));
        QCOMPARE(doc.undoStack()->count(), undoBeforeAuto + 1);
        const BitmapCanvas &pf = layer->findDrawing(dPaper)->layer(ArtLayer::Colour).bitmap;
        QCOMPARE(sampleBitmap(pf, QPointF(0, 0)), QColor(220, 50, 50));
        QCOMPARE(sampleBitmap(pf, QPointF(-32, 0)).alpha(), 0); // white paper exterior stays transparent!

        // Undo removes sub-layer, stroke, AND auto-updated flats in ONE step!
        doc.undoStack()->undo();
        QVERIFY(layer->findDrawing(dPaper)->layer(ArtLayer::Colour).bitmap.isNull());

        // 2. Rough sub-layer bitmap lines (ArtLayer::Line empty!).
        const Uid roughSub = doc.addSubLayer(
            layer->uid, QStringLiteral("Rough"), SubLayerDef::Role::Rough, ArtLayer::Line, ArtMode::Bitmap);
        QVERIFY(roughSub != 0);
        const QString dRough = doc.createDrawing(layer->uid, 1);
        doc.setCurrentFrame(1);
        {
            Drawing *d = layer->findDrawing(dRough);
            QVERIFY(d);
            const Drawing before = *d;
            QImage rimg(60, 60, QImage::Format_ARGB32_Premultiplied);
            rimg.fill(Qt::transparent);
            const QColor blueRough(60, 120, 220, 190);
            fillRectPixels(rimg, QRect(10, 10, 40, 3), blueRough);
            fillRectPixels(rimg, QRect(10, 47, 40, 3), blueRough);
            fillRectPixels(rimg, QRect(10, 10, 3, 40), blueRough);
            fillRectPixels(rimg, QRect(47, 10, 3, 40), blueRough);
            d->subArt[roughSub].bitmap = { rimg, QPointF(-30, -30), 1.0 };
            doc.commitDrawing(layer->uid, dRough, before, QStringLiteral("rough sublayer"));
        }

        doc.setCurrentColor(green);
        ColorizeMaskTool::settings().solver.includeRoughSubLayers = true;
        QVERIFY(tool.addKeyStroke({ { -4, 0 }, { 4, 0 } }, false));
        const BitmapCanvas &rf = layer->findDrawing(dRough)->layer(ArtLayer::Colour).bitmap;
        QCOMPARE(sampleBitmap(rf, QPointF(0, 0)), QColor(50, 185, 90));
        QCOMPARE(sampleBitmap(rf, QPointF(-26, 0)).alpha(), 0);
    }

    void heldCelsBatchUpdateAndUndo()
    {
        Document doc;
        doc.setSceneSettings(320, 240, 24, 6, Qt::white);
        Layer *layer = doc.currentLayer();
        QVERIFY(layer);

        ColorId amber = 0, teal = 0;
        doc.modifyPalettes(QStringLiteral("Palette"), [&](PaletteList &list) {
            amber = list.palettes.first().addSolid(QStringLiteral("Amber"), QColor(235, 165, 30));
            teal = list.palettes.first().addSolid(QStringLiteral("Teal"), QColor(30, 170, 165));
        });

        const Uid maskUid = ensureMaskSubLayer(doc, layer->uid);
        QVERIFY(maskUid != 0);

        auto makeBoxLines = []() {
            QImage img(60, 60, QImage::Format_ARGB32_Premultiplied);
            img.fill(Qt::transparent);
            fillRectPixels(img, QRect(10, 10, 40, 3), Qt::black);
            fillRectPixels(img, QRect(10, 47, 40, 3), Qt::black);
            fillRectPixels(img, QRect(10, 10, 3, 40), Qt::black);
            fillRectPixels(img, QRect(47, 10, 3, 40), Qt::black);
            return BitmapCanvas { img, QPointF(-30, -30), 1.0 };
        };

        Drawing d1;
        d1.name = QStringLiteral("1");
        d1.layer(ArtLayer::Line).bitmap = makeBoxLines();
        VectorStroke s1;
        s1.uid = newUid();
        s1.type = StrokeType::Pencil;
        s1.color = amber;
        s1.width = 6.0f;
        s1.points = { { { -5, 0 } }, { { 5, 0 } } };
        d1.subArt[maskUid].strokes.push_back(s1);

        Drawing d2;
        d2.name = QStringLiteral("2");
        d2.layer(ArtLayer::Line).bitmap = makeBoxLines();
        VectorStroke s2 = s1;
        s2.uid = newUid();
        s2.color = teal;
        d2.subArt[maskUid].strokes.push_back(s2);

        layer->drawings.clear();
        layer->drawings[d1.name] = d1;
        layer->drawings[d2.name] = d2;
        layer->resizeExposure(6);
        layer->exposure = { "1", "1", "1", "2", "2", "" };

        Options opts;
        opts.applyTo = fillops::ApplyTo::AllDrawings;
        const int undo0 = doc.undoStack()->count();
        const Result r = updateColorizeMask(doc, opts);
        QVERIFY2(r.applied, qPrintable(r.error));
        QCOMPARE(r.drawingsUpdated, 2); // held cels deduplicated!
        QCOMPARE(doc.undoStack()->count(), undo0 + 1);

        QCOMPARE(sampleBitmap(layer->drawingAt(0)->layer(ArtLayer::Colour).bitmap, QPointF(0, 0)),
            QColor(235, 165, 30));
        QCOMPARE(sampleBitmap(layer->drawingAt(2)->layer(ArtLayer::Colour).bitmap, QPointF(0, 0)),
            QColor(235, 165, 30));
        QCOMPARE(sampleBitmap(layer->drawingAt(3)->layer(ArtLayer::Colour).bitmap, QPointF(0, 0)),
            QColor(30, 170, 165));
        QCOMPARE(sampleBitmap(layer->drawingAt(4)->layer(ArtLayer::Colour).bitmap, QPointF(0, 0)),
            QColor(30, 170, 165));

        // Single undo clears flats on both held cels!
        doc.undoStack()->undo();
        QVERIFY(layer->drawingAt(0)->layer(ArtLayer::Colour).bitmap.isNull());
        QVERIFY(layer->drawingAt(4)->layer(ArtLayer::Colour).bitmap.isNull());

        // A failed second cel must leave the first cel and all key strokes intact.
        auto &line = layer->drawingAt(4)->layer(ArtLayer::Line).bitmap;
        const auto small = line;
        line.image = QImage(4100, 60, QImage::Format_ARGB32_Premultiplied);
        line.image.fill(Qt::black);
        const int before = doc.undoStack()->index();
        const auto failure = bakeAndRemoveMask(doc, opts);
        QVERIFY(!failure.applied);
        QVERIFY(!failure.error.isEmpty());
        QCOMPARE(doc.undoStack()->index(), before);
        QCOMPARE(findMaskSubLayer(*layer), maskUid);
        QVERIFY(layer->drawingAt(0)->layer(ArtLayer::Colour).bitmap.isNull());
        QVERIFY(!layer->drawingAt(4)->subArt.at(maskUid).strokes.isEmpty());
        line = small;
        QVERIFY(bakeAndRemoveMask(doc, opts).applied);
        QCOMPARE(doc.undoStack()->index(), before + 1);
        QCOMPARE(findMaskSubLayer(*layer), Uid(0));
        doc.undoStack()->undo();
        QCOMPARE(findMaskSubLayer(*layer), maskUid);
        QVERIFY(layer->drawingAt(0)->layer(ArtLayer::Colour).bitmap.isNull());
    }

    void selectionLockAndAlphaLockHandling()
    {
        Document doc;
        doc.setSceneSettings(320, 240, 24, 6, Qt::white);
        Layer *layer = doc.currentLayer();
        QVERIFY(layer);
        doc.clearCells(layer->uid, 0, 5);

        ColorId orange = 0;
        doc.modifyPalettes(QStringLiteral("Palette"), [&](PaletteList &list) {
            orange = list.palettes.first().addSolid(QStringLiteral("Orange"), QColor(245, 130, 35));
        });
        doc.setCurrentColor(orange);

        const QString dn = doc.createDrawing(layer->uid, 0);
        {
            Drawing *d = layer->findDrawing(dn);
            QVERIFY(d);
            const Drawing before = *d;
            d->layer(ArtLayer::Line).bitmap = makeRoughTwoRoomLines();
            doc.commitDrawing(layer->uid, dn, before, QStringLiteral("lines"));
        }

        ColorizeMaskTool tool;
        tool.setContext(&doc, nullptr, nullptr);
        QVERIFY(tool.addKeyStroke({ { -30, 0 }, { -15, 0 } }, false));
        QVERIFY(tool.addKeyStroke({ { 10, 0 }, { 40, 0 } }, false));
        const Uid maskUid = findMaskSubLayer(*layer);

        const int undo0 = doc.undoStack()->count();

        // 1. Locked layer refused.
        layer->locked = true;
        QVERIFY(!updateColorizeMask(doc).applied);
        QVERIFY(!tool.addKeyStroke({ { 0, 0 } }, false));
        QCOMPARE(doc.undoStack()->count(), undo0);
        layer->locked = false;

        // 2. Hidden layer refused.
        layer->visible = false;
        QVERIFY(!updateColorizeMask(doc).applied);
        QCOMPARE(doc.undoStack()->count(), undo0);
        layer->visible = true;

        // 3. File-linked layer refused.
        layer->fileSource = QStringLiteral("/tmp/linked.png");
        QVERIFY(!updateColorizeMask(doc).applied);
        QCOMPARE(doc.undoStack()->count(), undo0);
        layer->fileSource.clear();

        // 4. Locked ColorizeMask sub-layer refused.
        doc.modifySubLayer(layer->uid, maskUid, QStringLiteral("LockMask"),
            [](SubLayerDef &s) { s.locked = true; });
        const int undoAfterLock = doc.undoStack()->count();
        QVERIFY(!updateColorizeMask(doc).applied);
        QVERIFY(!tool.addKeyStroke({ { 0, 0 } }, false));
        QCOMPARE(doc.undoStack()->count(), undoAfterLock);
        doc.modifySubLayer(layer->uid, maskUid, QStringLiteral("UnlockMask"),
            [](SubLayerDef &s) { s.locked = false; });

        // 5. lockAlpha on empty Colour bitmap -> refused cleanly.
        layer->lockAlpha = true;
        const int undoBeforeAlpha = doc.undoStack()->count();
        QVERIFY(!updateColorizeMask(doc).applied);
        QCOMPARE(doc.undoStack()->count(), undoBeforeAlpha);

        // Give Colour bitmap a small pre-existing opaque blue patch at (-30..-10, -10..10):
        // lockAlpha updates ONLY that opaque patch to orange, leaving right side transparent!
        {
            Drawing *d = layer->findDrawing(dn);
            const Drawing before = *d;
            QImage existing(20, 20, QImage::Format_ARGB32_Premultiplied);
            existing.fill(Qt::blue);
            d->layer(ArtLayer::Colour).bitmap = { existing, QPointF(-30, -10), 1.0 };
            doc.commitDrawing(layer->uid, dn, before, QStringLiteral("seed alpha"));
        }
        const Result rAlpha = updateColorizeMask(doc);
        QVERIFY2(rAlpha.applied, qPrintable(rAlpha.error));
        QCOMPARE(sampleBitmap(layer->findDrawing(dn)->layer(ArtLayer::Colour).bitmap, QPointF(-20, 0)),
            QColor(245, 130, 35));
        QCOMPARE(sampleBitmap(layer->findDrawing(dn)->layer(ArtLayer::Colour).bitmap, QPointF(10, 0))
                     .alpha(),
            0);
        doc.undoStack()->undo(); // revert update
        doc.undoStack()->undo(); // revert seed alpha
        layer->lockAlpha = false;

        // 6. SelectionMask covering ONLY left half (-50..0, -30..30):
        //    only left room gets painted orange; right room stays transparent!
        QPainterPath leftSel;
        leftSel.addRect(QRectF(-50, -30, 50, 60));
        doc.setSelection(SelectionMask::fromPath(leftSel), QStringLiteral("LeftSel"));
        const Result rSel = updateColorizeMask(doc);
        QVERIFY2(rSel.applied, qPrintable(rSel.error));
        QCOMPARE(sampleBitmap(layer->findDrawing(dn)->layer(ArtLayer::Colour).bitmap, QPointF(-25, 0)),
            QColor(245, 130, 35));
        QCOMPARE(sampleBitmap(layer->findDrawing(dn)->layer(ArtLayer::Colour).bitmap, QPointF(10, 0))
                     .alpha(),
            0);
        doc.clearSelection();
    }

    void transformedArtAndReferenceLayerLines()
    {
        Document doc;
        doc.setSceneSettings(640, 480, 24, 6, Qt::white);

        // Reference line layer (rotated & offset).
        Layer *refLayer = doc.addLayer(LayerType::Drawing, QStringLiteral("RefLines"));
        QVERIFY(refLayer);
        refLayer->reference = true;
        refLayer->transform.channel(Channel::PosX).setBaseValue(30.0);
        refLayer->transform.channel(Channel::PosY).setBaseValue(-20.0);
        doc.clearCells(refLayer->uid, 0, 5);
        const QString rn = doc.createDrawing(refLayer->uid, 0);
        {
            Drawing *rd = refLayer->findDrawing(rn);
            QVERIFY(rd);
            const Drawing before = *rd;
            QImage img(80, 80, QImage::Format_ARGB32_Premultiplied);
            img.fill(Qt::transparent);
            fillRectPixels(img, QRect(10, 10, 60, 4), Qt::black);
            fillRectPixels(img, QRect(10, 66, 60, 4), Qt::black);
            fillRectPixels(img, QRect(10, 10, 4, 60), Qt::black);
            fillRectPixels(img, QRect(66, 10, 4, 60), Qt::black);
            rd->layer(ArtLayer::Line).bitmap = { img, QPointF(-40, -40), 1.0 };
            doc.commitDrawing(refLayer->uid, rn, before, QStringLiteral("ref box"));
        }

        // Target colour layer under a rotated/translated Peg with its own scale (NO own lines!).
        Layer *peg = doc.addLayer(LayerType::Peg, QStringLiteral("PaintPeg"));
        QVERIFY(peg);
        peg->transform.channel(Channel::PosX).setBaseValue(-15.0);
        peg->transform.channel(Channel::PosY).setBaseValue(25.0);
        peg->transform.channel(Channel::Rotation).setBaseValue(15.0);

        Layer *paintLayer = doc.addLayer(LayerType::Drawing, QStringLiteral("Flats"), peg->uid);
        QVERIFY(paintLayer);
        paintLayer->transform.channel(Channel::ScaleX).setBaseValue(1.25);
        paintLayer->transform.channel(Channel::ScaleY).setBaseValue(1.25);
        doc.clearCells(paintLayer->uid, 0, 5);
        const QString pn = doc.createDrawing(paintLayer->uid, 0);
        QVERIFY(!pn.isEmpty());

        ColorId lavender = 0;
        doc.modifyPalettes(QStringLiteral("Palette"), [&](PaletteList &list) {
            lavender = list.palettes.first().addSolid(QStringLiteral("Lavender"), QColor(165, 130, 235));
        });
        doc.setCurrentLayer(paintLayer->uid);
        doc.setCurrentColor(lavender);

        // Draw key stroke in STAGE coordinates right inside the Reference layer's box center!
        const QPointF stageCenter = refLayer->worldTransform(0).map(QPointF(0, 0));
        const QPointF stageOutside = refLayer->worldTransform(0).map(QPointF(55, 0));

        ColorizeMaskTool tool;
        tool.setContext(&doc, nullptr, nullptr);
        ColorizeMaskTool::settings().solver.refer = fillops::Refer::Reference;
        QVERIFY(tool.addKeyStroke({ stageCenter + QPointF(-5, 0), stageCenter + QPointF(5, 0) }, false));
        QVERIFY(tool.updateFlats());

        const BitmapCanvas &flats = paintLayer->findDrawing(pn)->layer(ArtLayer::Colour).bitmap;
        const QTransform invPaint = paintLayer->worldTransform(0).inverted();
        QCOMPARE(sampleBitmap(flats, invPaint.map(stageCenter)), QColor(165, 130, 235));
        QCOMPARE(sampleBitmap(flats, invPaint.map(stageOutside)).alpha(), 0);
    }

    void projectReopeningPreservesEditableMaskAndFlats()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.filePath(QStringLiteral("colorize_mask.wpro"));
        Uid layerUid = 0;
        Uid maskUid = 0;
        ColorId skinId = 0;
        const QColor skinInitial(240, 195, 160);
        const QColor skinUpdated(210, 155, 115);

        {
            Document doc;
            doc.setSceneSettings(320, 240, 24, 6, Qt::white);
            Layer *layer = doc.currentLayer();
            QVERIFY(layer);
            layerUid = layer->uid;
            doc.clearCells(layerUid, 0, 5);

            doc.modifyPalettes(QStringLiteral("Palette"), [&](PaletteList &list) {
                skinId = list.palettes.first().addSolid(QStringLiteral("Skin"), skinInitial);
            });
            doc.setCurrentColor(skinId);

            const QString dn = doc.createDrawing(layerUid, 0);
            {
                Drawing *d = layer->findDrawing(dn);
                const Drawing before = *d;
                d->layer(ArtLayer::Line).bitmap = makeRoughTwoRoomLines();
                doc.commitDrawing(layerUid, dn, before, QStringLiteral("rough"));
            }

            ColorizeMaskTool tool;
            tool.setContext(&doc, nullptr, nullptr);
            QVERIFY(tool.addKeyStroke({ { -30, 0 }, { -15, 0 } }, false));
            QVERIFY(tool.addKeyStroke({ { 24, 0 }, { 26, 0 } }, true)); // transparent stroke
            QVERIFY(tool.updateFlats());
            maskUid = findMaskSubLayer(*layer);
            QVERIFY(maskUid != 0);

            QString err;
            QVERIFY2(io::saveScene(doc.scene(), path, &err), qPrintable(err));
        }

        // Reopen into a fresh Document!
        QString err;
        std::unique_ptr<Scene> loaded = io::loadScene(path, &err);
        QVERIFY2(loaded != nullptr, qPrintable(err));
        Document reopened;
        reopened.resetScene(std::move(loaded), path);

        Layer *rl = reopened.layer(layerUid);
        QVERIFY(rl);
        QCOMPARE(findMaskSubLayer(*rl), maskUid);
        QCOMPARE(rl->subLayer(maskUid)->role, SubLayerDef::Role::ColorizeMask);
        const Drawing *rd = rl->drawingAt(0);
        QVERIFY(rd);
        // Both colour and transparent key strokes survived .wpro round-trip!
        QCOMPARE(rd->subArt.at(maskUid).strokes.size(), 2);
        QVERIFY(!isTransparentKeyStroke(rd->subArt.at(maskUid).strokes[0]));
        QVERIFY(isTransparentKeyStroke(rd->subArt.at(maskUid).strokes[1]));
        // Initial flats survived!
        QCOMPARE(sampleBitmap(rd->layer(ArtLayer::Colour).bitmap, QPointF(-25, 0)), skinInitial);
        QCOMPARE(sampleBitmap(rd->layer(ArtLayer::Colour).bitmap, QPointF(25, 0)).alpha(), 0);

        // Edit the palette swatch after reopening and re-run Update -> flats update live!
        reopened.modifyPalettes(QStringLiteral("TweakSkin"), [&](PaletteList &list) {
            if (Swatch *sw = list.palettes.first().find(skinId))
                sw->color = skinUpdated;
        });
        reopened.setCurrentLayer(layerUid);
        reopened.setCurrentFrame(0);
        const Result rRe = updateColorizeMask(reopened);
        QVERIFY2(rRe.applied, qPrintable(rRe.error));
        QCOMPARE(sampleBitmap(rl->drawingAt(0)->layer(ArtLayer::Colour).bitmap, QPointF(-25, 0)),
            skinUpdated);
    }
};

QTEST_MAIN(TestColorizeMask)
#include "tst_colorize_mask.moc"
