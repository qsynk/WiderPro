// Editable per-effect filter masks (roadmap G166):
// painting/erasing coverage, editing effect parameters non-destructively,
// toggling/inverting/deleting masks, feathered edges, transformed & held
// drawings, preview/export parity, save/reopen, older-file compatibility,
// EffectsPanel UI and Layer/Filter Mask commands.

#include "app/CommandRegistry.h"
#include "app/FilterMaskOps.h"
#include "core/CanvasSize.h"
#include "core/Document.h"
#include "core/EffectParams.h"
#include "core/Selection.h"
#include "io/ProjectIO.h"
#include "panels/effects/EffectsPanel.h"
#include "render/Renderer.h"
#include "tools/BrushTool.h"
#include "tools/ToolSupport.h"
#include "tools/drawing/EraserTool.h"

#include "TestSupport.h"

#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>
#include <QPainterPath>
#include <QTemporaryDir>
#include <QTest>
#include <QToolButton>
#include <QUndoStack>

#include <cmath>

using namespace wp;

namespace {

// 200 x 100 stage centred on (0, 0): stage (x, y) maps to pixel (x + 100, y + 50).
void setupSmallStage(Document &doc)
{
    doc.scene().width = 200;
    doc.scene().height = 100;
    doc.scene().backgroundColor = Qt::white;
    doc.notifyLayersChanged();
}

// Fill the current drawing's Line bitmap with a solid colour rectangle in local coords.
void fillDrawingRect(Document &doc, const QRect &localRect, const QColor &color)
{
    Drawing *d = doc.editableDrawing();
    QVERIFY(d != nullptr);
    BitmapCanvas &bm = d->layer(ArtLayer::Line).bitmap;
    bm.scale = 1.0;
    bm.origin = localRect.topLeft();
    bm.setImage(QImage(localRect.size(), QImage::Format_ARGB32_Premultiplied));
    bm.edit().fill(color);
}

QImage renderStageImage(const Scene &scene, int frame, bool output)
{
    QImage img(scene.width, scene.height, QImage::Format_ARGB32_Premultiplied);
    img.fill(scene.backgroundColor);
    QPainter p(&img);
    p.translate(scene.width / 2.0, scene.height / 2.0);
    Renderer::Options opt;
    opt.output = output;
    Renderer::drawStage(p, scene, frame, opt);
    p.end();
    return img;
}

QColor stagePixel(const QImage &img, double sx, double sy)
{
    const int x = int(std::floor(sx + img.width() / 2.0));
    const int y = int(std::floor(sy + img.height() / 2.0));
    if (x < 0 || y < 0 || x >= img.width() || y >= img.height())
        return QColor(0, 0, 0, 0);
    return img.pixelColor(x, y);
}

ToolEvent makeEvent(const QPointF &stagePos, Qt::MouseButton btn = Qt::LeftButton,
    Qt::MouseButtons btns = Qt::LeftButton)
{
    ToolEvent e;
    e.stagePos = stagePos;
    e.viewPos = stagePos;
    e.pressure = 1.0f;
    e.rawPressure = 1.0f;
    e.button = btn;
    e.buttons = btns;
    return e;
}

void strokeWithBrush(
    Document &doc, const QVector<QPointF> &pts, double size, double hardness = 1.0)
{
    BrushTool brush;
    brush.setContext(&doc, nullptr, nullptr);
    brush.editPreset([size, hardness](BrushPreset &p) {
        const QString id = p.id;
        p = BrushPreset{};
        p.id = id;
        p.size = size;
        p.opacity = 1.0;
        p.flow = 1.0;
        p.spacing = 0.1;
        p.mixing = 0.0;
        p.blend = BrushBlend::Normal;
        p.tip.shape = BrushTip::Shape::Round;
        p.tip.hardness = hardness;
    });
    QVERIFY(!pts.isEmpty());
    brush.press(makeEvent(pts.first()));
    for (int i = 1; i < pts.size(); ++i)
        brush.move(makeEvent(pts[i]));
    brush.release(makeEvent(pts.last(), Qt::LeftButton, Qt::NoButton));
}

void strokeWithEraser(
    Document &doc, const QVector<QPointF> &pts, double size, double hardness = 1.0)
{
    EraserTool eraser;
    eraser.setContext(&doc, nullptr, nullptr);
    eraser.settings().size = size;
    eraser.settings().pressureSize = false;
    eraser.settings().hardness = hardness;
    eraser.settings().eraseMode = EraserTool::Normal;
    QVERIFY(!pts.isEmpty());
    eraser.press(makeEvent(pts.first()));
    for (int i = 1; i < pts.size(); ++i)
        eraser.move(makeEvent(pts[i]));
    eraser.release(makeEvent(pts.last(), Qt::LeftButton, Qt::NoButton));
}

const CommandInfo *findCommand(const QVector<CommandInfo> &cmds, const QString &id)
{
    for (const CommandInfo &c : cmds) {
        if (c.id == id)
            return &c;
    }
    return nullptr;
}

bool isRed(const QColor &c)
{
    return c.red() > 210 && c.green() < 40 && c.blue() < 40;
}

bool isBlue(const QColor &c)
{
    return c.blue() > 210 && c.red() < 40 && c.green() < 40;
}

bool isGreen(const QColor &c)
{
    return c.green() > 180 && c.red() < 40 && c.blue() < 40;
}

} // namespace

class TestFilterMask : public QObject {
    Q_OBJECT

private slots:
    void paintEraseEditAndUndo()
    {
        Document doc;
        setupSmallStage(doc);
        Layer *l = doc.currentLayer();
        QVERIFY(l != nullptr);

        // Source art: opaque red rectangle across (-80,-40)..(80,40).
        fillDrawingRect(doc, QRect(-80, -40, 160, 80), QColor(240, 20, 20));
        const QImage originalArt = doc.currentDrawing()->layer(ArtLayer::Line).bitmap.image().copy();

        // Add a Tint (blue, 100%) effect with a hide-all filter mask.
        LayerEffect tint = LayerEffect::create(LayerEffect::Type::Tint);
        tint.params[QStringLiteral("color")] = QColor(20, 20, 240);
        tint.params[QStringLiteral("amount")] = 1.0;
        doc.modifyLayer(l->uid, QStringLiteral("Add Tint"),
            [tint](Layer &x) { x.effects.push_back(tint); });
        QVERIFY(addFilterMask(doc, l->uid, 0, /*revealAll=*/false, /*enterEdit=*/true));
        QCOMPARE(doc.editingEffectMask(), 0);
        QVERIFY(doc.editingMask());

        // Hide-all mask initially shows no effect anywhere.
        QImage img0 = renderStageImage(doc.scene(), 0, false);
        QVERIFY(isRed(stagePixel(img0, -40, 0)));
        QVERIFY(isRed(stagePixel(img0, 40, 0)));

        // Paint filter mask coverage on the right side (x = 20..60, y = 0).
        strokeWithBrush(doc, { QPointF(20, 0), QPointF(60, 0) }, 40.0, 1.0);

        // Source pixels must be preserved byte-for-byte.
        QCOMPARE(doc.currentDrawing()->layer(ArtLayer::Line).bitmap.image(), originalArt);

        QImage imgPainted = renderStageImage(doc.scene(), 0, false);
        QVERIFY(isRed(stagePixel(imgPainted, -40, 0)));
        QVERIFY(isBlue(stagePixel(imgPainted, 40, 0)));

        // Edit the effect non-destructively (change tint from blue to green) later.
        doc.modifyLayer(l->uid, QStringLiteral("Edit Tint Color"), [](Layer &x) {
            x.effects[0].params[QStringLiteral("color")] = QColor(20, 210, 20);
        });
        QImage imgEdited = renderStageImage(doc.scene(), 0, false);
        QVERIFY(isRed(stagePixel(imgEdited, -40, 0)));
        QVERIFY(isGreen(stagePixel(imgEdited, 40, 0)));
        QCOMPARE(doc.currentDrawing()->layer(ArtLayer::Line).bitmap.image(), originalArt);

        // Erase part of the painted coverage around (25, 0) while keeping (55, 0).
        strokeWithEraser(doc, { QPointF(25, 0), QPointF(25, 0) }, 16.0, 1.0);
        QImage imgErased = renderStageImage(doc.scene(), 0, false);
        QVERIFY(isRed(stagePixel(imgErased, 25, 0)));
        QVERIFY(isGreen(stagePixel(imgErased, 55, 0)));
        QCOMPARE(doc.currentDrawing()->layer(ArtLayer::Line).bitmap.image(), originalArt);

        // Undo erase -> (25, 0) is green again.
        doc.undoStack()->undo();
        QImage imgUndoErase = renderStageImage(doc.scene(), 0, false);
        QVERIFY(isGreen(stagePixel(imgUndoErase, 25, 0)));

        // Undo colour edit -> blue again.
        doc.undoStack()->undo();
        QImage imgUndoColor = renderStageImage(doc.scene(), 0, false);
        QVERIFY(isBlue(stagePixel(imgUndoColor, 40, 0)));

        // Undo brush paint -> entire layer is red again.
        doc.undoStack()->undo();
        QImage imgUndoPaint = renderStageImage(doc.scene(), 0, false);
        QVERIFY(isRed(stagePixel(imgUndoPaint, 40, 0)));

        // Redo all three -> erased green state returns.
        doc.undoStack()->redo();
        doc.undoStack()->redo();
        doc.undoStack()->redo();
        QImage imgRedoAll = renderStageImage(doc.scene(), 0, false);
        QVERIFY(isRed(stagePixel(imgRedoAll, 25, 0)));
        QVERIFY(isGreen(stagePixel(imgRedoAll, 55, 0)));

        // Also test Reveal-All ("Mask Out Area"): eraser masks out effect, brush restores it.
        QVERIFY(fillFilterMask(doc, l->uid, 0, /*visible=*/true));
        QImage imgFull = renderStageImage(doc.scene(), 0, false);
        QVERIFY(isGreen(stagePixel(imgFull, -40, 0)));
        QVERIFY(isGreen(stagePixel(imgFull, 40, 0)));

        strokeWithEraser(doc, { QPointF(-40, 0), QPointF(-40, 0) }, 24.0, 1.0);
        QImage imgMaskedOut = renderStageImage(doc.scene(), 0, false);
        QVERIFY(isRed(stagePixel(imgMaskedOut, -40, 0)));
        QVERIFY(isGreen(stagePixel(imgMaskedOut, 40, 0)));

        strokeWithBrush(doc, { QPointF(-40, 0), QPointF(-40, 0) }, 24.0, 1.0);
        QImage imgRestored = renderStageImage(doc.scene(), 0, false);
        QVERIFY(isGreen(stagePixel(imgRestored, -40, 0)));
    }

    void featheredEdges()
    {
        Document doc;
        setupSmallStage(doc);
        Layer *l = doc.currentLayer();
        QVERIFY(l != nullptr);

        fillDrawingRect(doc, QRect(-80, -40, 160, 80), QColor(240, 10, 10));

        LayerEffect tint = LayerEffect::create(LayerEffect::Type::Tint);
        tint.params[QStringLiteral("color")] = QColor(10, 10, 240);
        tint.params[QStringLiteral("amount")] = 1.0;
        doc.modifyLayer(l->uid, QStringLiteral("Add Tint"),
            [tint](Layer &x) { x.effects.push_back(tint); });
        QVERIFY(addFilterMask(doc, l->uid, 0, false, true));

        // 1) Soft brush (hardness = 0) at stage origin -> feathered circular blend.
        strokeWithBrush(doc, { QPointF(0, 0), QPointF(0, 0) }, 60.0, 0.0);
        QImage imgBrush = renderStageImage(doc.scene(), 0, false);
        QVERIFY(isBlue(stagePixel(imgBrush, 0, 0)));
        QVERIFY(isRed(stagePixel(imgBrush, 45, 0)));

        int midCount = 0;
        for (int x = 1; x <= 40; ++x) {
            const QColor c = stagePixel(imgBrush, x, 0);
            if (c.red() > 40 && c.red() < 200 && c.blue() > 40 && c.blue() < 200)
                ++midCount;
        }
        QVERIFY2(midCount >= 4, "Soft brush filter mask should produce feathered transition pixels");

        // Verify premultiplied RGBA invariant across the entire rendered image.
        for (int y = 0; y < imgBrush.height(); ++y) {
            const auto *line = reinterpret_cast<const QRgb *>(imgBrush.constScanLine(y));
            for (int x = 0; x < imgBrush.width(); ++x) {
                const int a = qAlpha(line[x]);
                QVERIFY(qRed(line[x]) <= a && qGreen(line[x]) <= a && qBlue(line[x]) <= a);
            }
        }

        // 2) Feathered selection converted into a filter mask.
        QPainterPath rectPath;
        rectPath.addRect(QRectF(0, -40, 80, 80));
        SelectionMask sel = SelectionMask::fromPath(rectPath, true, 1.0).feathered(10.0);
        doc.setSelection(sel, QStringLiteral("Select Right"));
        QVERIFY(applySelectionToFilterMask(doc, l->uid, 0));

        QImage imgSel = renderStageImage(doc.scene(), 0, false);
        QVERIFY(isRed(stagePixel(imgSel, -30, 0)));
        QVERIFY(isBlue(stagePixel(imgSel, 30, 0)));
        const QColor edge = stagePixel(imgSel, 0, 0);
        QVERIFY2(edge.red() > 60 && edge.red() < 190 && edge.blue() > 60 && edge.blue() < 190,
            "Feathered selection filter mask edge should blend ~50%");
    }

    void toggleInvertStackColourOverrideAndLock()
    {
        Document doc;
        setupSmallStage(doc);
        Layer *l = doc.currentLayer();
        QVERIFY(l != nullptr);

        // Draw a vector fill with a palette colour so ColourOverride can remap it too.
        QVERIFY(!doc.scene().palettes.isEmpty());
        const ColorId redId
            = doc.scene().palettes.palettes.first().addSolid(QStringLiteral("MaskRed"), QColor(230, 20, 20));
        QVERIFY(redId != 0);
        FillRegion fill;
        fill.uid = newUid();
        fill.color = redId;
        fill.path.addRect(QRectF(-80, -40, 160, 80));
        Drawing *d = doc.editableDrawing();
        QVERIFY(d != nullptr);
        d->layer(ArtLayer::Colour).fills.push_back(fill);

        // Effect 0: Tint green, masked to right half.
        LayerEffect fx0 = LayerEffect::create(LayerEffect::Type::Tint);
        fx0.params[QStringLiteral("color")] = QColor(20, 220, 20);
        fx0.params[QStringLiteral("amount")] = 1.0;
        // Effect 1: Tint blue, masked to left half.
        LayerEffect fx1 = LayerEffect::create(LayerEffect::Type::Tint);
        fx1.params[QStringLiteral("color")] = QColor(20, 20, 230);
        fx1.params[QStringLiteral("amount")] = 1.0;

        doc.modifyLayer(l->uid, QStringLiteral("Add Two Tints"), [fx0, fx1](Layer &x) {
            x.effects.push_back(fx0);
            x.effects.push_back(fx1);
        });

        QPainterPath rightPath;
        rightPath.addRect(QRectF(20, -40, 60, 80));
        doc.setSelection(SelectionMask::fromPath(rightPath, false, 1.0), QStringLiteral("Select Right"));
        QVERIFY(addFilterMaskFromSelection(doc, l->uid, 0, false));

        QPainterPath leftPath;
        leftPath.addRect(QRectF(-80, -40, 60, 80));
        doc.setSelection(SelectionMask::fromPath(leftPath, false, 1.0), QStringLiteral("Select Left"));
        QVERIFY(addFilterMaskFromSelection(doc, l->uid, 1, false));
        doc.clearSelection();

        // Stacked independent filter masks: left=blue, center=original red, right=green.
        QImage stacked = renderStageImage(doc.scene(), 0, false);
        QVERIFY(isBlue(stagePixel(stacked, -50, 0)));
        QVERIFY(isRed(stagePixel(stacked, 0, 0)));
        QVERIFY(isGreen(stagePixel(stacked, 50, 0)));

        // Disable mask on effect 0 -> green tint applies everywhere before effect 1 masks blue on left.
        QVERIFY(setFilterMaskEnabled(doc, l->uid, 0, false));
        QImage maskDisabled = renderStageImage(doc.scene(), 0, false);
        QVERIFY(isGreen(stagePixel(maskDisabled, 0, 0)));
        QVERIFY(isGreen(stagePixel(maskDisabled, 50, 0)));
        QVERIFY(isBlue(stagePixel(maskDisabled, -50, 0)));

        // Re-enable mask on effect 0 -> center returns to red.
        QVERIFY(setFilterMaskEnabled(doc, l->uid, 0, true));
        QImage maskReenabled = renderStageImage(doc.scene(), 0, false);
        QVERIFY(isRed(stagePixel(maskReenabled, 0, 0)));

        // Invert mask on effect 0 -> center becomes green, right becomes red.
        QVERIFY(invertFilterMask(doc, l->uid, 0));
        QImage inverted = renderStageImage(doc.scene(), 0, false);
        QVERIFY(isGreen(stagePixel(inverted, 0, 0)));
        QVERIFY(isRed(stagePixel(inverted, 50, 0)));

        // Delete mask on effect 0 -> full green again; undo restores inverted mask.
        QVERIFY(deleteFilterMask(doc, l->uid, 0));
        QVERIFY(!l->effects[0].mask.has_value());
        doc.undoStack()->undo();
        QVERIFY(l->effects[0].mask.has_value());

        // Test masked ColourOverride on a Drawing layer.
        LayerEffect ov = LayerEffect::create(LayerEffect::Type::ColourOverride);
        ov.params[QStringLiteral("pairs")] = colorOverridesToVariant(
            { ColorOverridePair{ redId, 0, QColor(240, 230, 20) } });
        doc.modifyLayer(l->uid, QStringLiteral("Replace With ColourOverride"), [ov](Layer &x) {
            x.effects.clear();
            x.effects.push_back(ov);
        });
        doc.setSelection(SelectionMask::fromPath(rightPath, false, 1.0), QStringLiteral("Select Right"));
        QVERIFY(addFilterMaskFromSelection(doc, l->uid, 0, false));
        doc.clearSelection();

        QImage ovImg = renderStageImage(doc.scene(), 0, false);
        const QColor ovLeft = stagePixel(ovImg, -50, 0);
        const QColor ovRight = stagePixel(ovImg, 50, 0);
        QVERIFY(isRed(ovLeft));
        QVERIFY2(ovRight.red() > 210 && ovRight.green() > 200 && ovRight.blue() < 50,
            "Masked ColourOverride should remap colour only inside the painted mask");

        // Locked layer refuses all filter mask edits.
        doc.modifyLayer(l->uid, QStringLiteral("Lock Layer"), [](Layer &x) { x.locked = true; });
        QVERIFY(!setFilterMaskEnabled(doc, l->uid, 0, false));
        QVERIFY(!invertFilterMask(doc, l->uid, 0));
        QVERIFY(!deleteFilterMask(doc, l->uid, 0));
        QVERIFY(l->effects[0].mask.has_value());
        QVERIFY(l->effects[0].mask->enabled);
    }

    void transformedAndHeldDrawings()
    {
        Document doc;
        setupSmallStage(doc);
        doc.scene().frameCount = 6;

        // Parent Peg translated by (+30, -10) and rotated 90 degrees.
        Layer *peg = doc.addLayer(LayerType::Peg, QStringLiteral("ParentPeg"));
        QVERIFY(peg != nullptr);
        const Uid pegUid = peg->uid;
        doc.modifyLayer(pegUid, QStringLiteral("Transform Peg"), [](Layer &x) {
            x.transform.channel(Channel::PosX).setKey(0, 30.0);
            x.transform.channel(Channel::PosY).setKey(0, -10.0);
            x.transform.channel(Channel::Rotation).setKey(0, 90.0);
        });

        Layer *child = doc.addLayer(LayerType::Drawing, QStringLiteral("TransformedCel"), pegUid);
        QVERIFY(child != nullptr);
        const Uid childUid = child->uid;
        doc.setCurrentLayer(childUid);
        doc.setCurrentFrame(0);

        // Create a single held cel exposed across frames 0..3.
        Drawing *d = doc.editableDrawing();
        QVERIFY(d != nullptr);
        const QString celName = d->name;
        fillDrawingRect(doc, QRect(-20, -20, 40, 40), QColor(235, 20, 20));
        child->resizeExposure(6);
        for (int f = 0; f <= 3; ++f)
            child->exposure[f] = celName;

        // Animate child local PosX across frames 0..3: 0 -> 30.
        doc.modifyLayer(childUid, QStringLiteral("Animate Child"), [](Layer &x) {
            x.transform.channel(Channel::PosX).setKey(0, 0.0);
            x.transform.channel(Channel::PosX).setKey(3, 30.0);
        });

        // Add Tint blue with hide-all linked filter mask and paint on the transformed cel at frame 0.
        LayerEffect tint = LayerEffect::create(LayerEffect::Type::Tint);
        tint.params[QStringLiteral("color")] = QColor(20, 20, 235);
        tint.params[QStringLiteral("amount")] = 1.0;
        doc.modifyLayer(childUid, QStringLiteral("Add Tint"),
            [tint](Layer &x) { x.effects.push_back(tint); });
        QVERIFY(addFilterMask(doc, childUid, 0, false, true));

        // Paint at the stage position corresponding to local (+10, 0) at frame 0.
        const QPointF stageTarget0 = child->worldTransform(0).map(QPointF(10, 0));
        const QPointF stageUntouched0 = child->worldTransform(0).map(QPointF(-10, 0));
        strokeWithBrush(doc, { stageTarget0, stageTarget0 }, 14.0, 1.0);

        // Linked mask follows the transformed held cel across every held frame 0..3!
        for (int f = 0; f <= 3; ++f) {
            QImage frameImg = renderStageImage(doc.scene(), f, false);
            const QPointF pHit = child->worldTransform(f).map(QPointF(10, 0));
            const QPointF pMiss = child->worldTransform(f).map(QPointF(-10, 0));
            QVERIFY2(isBlue(stagePixel(frameImg, pHit.x(), pHit.y())),
                qPrintable(QStringLiteral("Linked filter mask missed transformed held cel at frame %1").arg(f)));
            QVERIFY2(isRed(stagePixel(frameImg, pMiss.x(), pMiss.y())),
                qPrintable(QStringLiteral("Linked filter mask leaked onto untouched side at frame %1").arg(f)));
        }

        // Unlink the mask and place a stage-space mask at stageTarget0:
        // at frame 0 it hits local (+10, 0), while at frame 3 the cel has moved away
        // so the stage-pinned mask no longer covers local (+10, 0).
        QVERIFY(setFilterMaskLinked(doc, childUid, 0, false));
        QVERIFY(fillFilterMask(doc, childUid, 0, false));
        doc.setCurrentFrame(0);
        doc.setEditingEffectMask(0);
        strokeWithBrush(doc, { stageTarget0, stageTarget0 }, 14.0, 1.0);

        QImage unlinkedF0 = renderStageImage(doc.scene(), 0, false);
        QVERIFY(isBlue(stagePixel(unlinkedF0, stageTarget0.x(), stageTarget0.y())));
        QVERIFY(isRed(stagePixel(unlinkedF0, stageUntouched0.x(), stageUntouched0.y())));

        const QPointF pMoved3 = child->worldTransform(3).map(QPointF(10, 0));
        QImage unlinkedF3 = renderStageImage(doc.scene(), 3, false);
        QVERIFY2(isRed(stagePixel(unlinkedF3, pMoved3.x(), pMoved3.y())),
            "Unlinked filter mask should remain fixed in stage space as the cel moves");
    }

    void previewAndExportParity()
    {
        Document doc;
        setupSmallStage(doc);
        Layer *l = doc.currentLayer();
        QVERIFY(l != nullptr);

        // Two-tone drawing so both Blur and Tint visibly alter pixels.
        fillDrawingRect(doc, QRect(-80, -40, 80, 80), QColor(235, 30, 30));
        {
            Drawing *d = doc.currentDrawing();
            BitmapCanvas &bm = d->layer(ArtLayer::Line).bitmap;
            QVERIFY(bm.ensureCovers(QRectF(-80, -40, 160, 80)));
            QPainter p(&bm.edit());
            p.fillRect(QRectF(QPointF(0, -40) - bm.origin, QSizeF(80, 80)), QColor(235, 220, 30));
        }

        LayerEffect blur = LayerEffect::create(LayerEffect::Type::Blur);
        blur.params[QStringLiteral("radius")] = 6.0;
        LayerEffect tint = LayerEffect::create(LayerEffect::Type::Tint);
        tint.params[QStringLiteral("color")] = QColor(30, 80, 235);
        tint.params[QStringLiteral("amount")] = 0.7;

        doc.modifyLayer(l->uid, QStringLiteral("Add Blur And Tint"), [blur, tint](Layer &x) {
            x.effects.push_back(blur);
            x.effects.push_back(tint);
        });

        QPainterPath p0;
        p0.addRect(QRectF(-20, -40, 40, 80));
        doc.setSelection(SelectionMask::fromPath(p0, true, 1.0).feathered(5.0), QStringLiteral("Sel Blur"));
        QVERIFY(addFilterMaskFromSelection(doc, l->uid, 0, false));

        QPainterPath p1;
        p1.addRect(QRectF(10, -40, 70, 80));
        doc.setSelection(SelectionMask::fromPath(p1, true, 1.0).feathered(4.0), QStringLiteral("Sel Tint"));
        QVERIFY(addFilterMaskFromSelection(doc, l->uid, 1, false));
        doc.clearSelection();

        const QImage preview = renderStageImage(doc.scene(), 0, /*output=*/false);
        const QImage exportDraw = renderStageImage(doc.scene(), 0, /*output=*/true);
        const QImage exportFrame = Renderer::renderFrame(doc.scene(), 0, 1.0, false);

        QCOMPARE(preview, exportDraw);
        QCOMPARE(exportDraw, exportFrame);
    }

    void saveReopenAndOlderFileCompatibility()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.filePath(QStringLiteral("filter_mask.wpro"));

        Document doc;
        setupSmallStage(doc);
        Layer *l = doc.currentLayer();
        QVERIFY(l != nullptr);
        fillDrawingRect(doc, QRect(-80, -40, 160, 80), QColor(235, 25, 25));

        // Effect 0: masked Tint (feathered, unlinked, enabled).
        LayerEffect maskedFx = LayerEffect::create(LayerEffect::Type::Tint);
        maskedFx.params[QStringLiteral("color")] = QColor(25, 25, 235);
        maskedFx.params[QStringLiteral("amount")] = 1.0;
        // Effect 1: unmasked Blur (must NOT write a "mask" key to JSON).
        LayerEffect unmaskedFx = LayerEffect::create(LayerEffect::Type::Blur);
        unmaskedFx.params[QStringLiteral("radius")] = 2.0;

        doc.modifyLayer(l->uid, QStringLiteral("Add Effects"), [maskedFx, unmaskedFx](Layer &x) {
            x.effects.push_back(maskedFx);
            x.effects.push_back(unmaskedFx);
        });

        QPainterPath rightPath;
        rightPath.addRect(QRectF(10, -40, 70, 80));
        doc.setSelection(SelectionMask::fromPath(rightPath, true, 1.0).feathered(6.0), QStringLiteral("Sel"));
        QVERIFY(addFilterMaskFromSelection(doc, l->uid, 0, false));
        doc.clearSelection();
        QVERIFY(setFilterMaskLinked(doc, l->uid, 0, false));

        const QImage beforeSave = Renderer::renderFrame(doc.scene(), 0, 1.0, false);
        const QImage origMaskImg = l->effects[0].mask->art.bitmap.image().copy();

        QString err;
        QVERIFY2(io::saveScene(doc.scene(), path, &err), qPrintable(err));

        // Verify JSON cleanliness: masked effect has "mask", unmasked effect omits "mask".
        const QJsonObject rootJson = io::sceneToJson(doc.scene());
        const QJsonObject sceneObj = rootJson.value(QStringLiteral("scene")).toObject();
        const QJsonArray layersJson = sceneObj.value(QStringLiteral("layers")).toArray();
        QVERIFY(!layersJson.isEmpty());
        const QJsonArray fxJson = layersJson[0].toObject().value(QStringLiteral("effects")).toArray();
        QCOMPARE(fxJson.size(), 2);
        QVERIFY(fxJson[0].toObject().contains(QStringLiteral("mask")));
        QVERIFY(!fxJson[1].toObject().contains(QStringLiteral("mask")));

        // Reopen from disk and check full fidelity + continued editability.
        auto loaded = io::loadScene(path, &err);
        QVERIFY2(loaded != nullptr, qPrintable(err));
        const QVector<Layer *> loadedLayers = loaded->layersInOrder();
        QVERIFY(!loadedLayers.isEmpty());
        Layer *ll = loadedLayers.first();
        QCOMPARE(ll->effects.size(), 2);
        QVERIFY(ll->effects[0].mask.has_value());
        QVERIFY(ll->effects[0].mask->enabled);
        QVERIFY(!ll->effects[0].mask->linked);
        QVERIFY(!ll->effects[0].mask->outsideVisible);
        QCOMPARE(ll->effects[0].mask->art.bitmap.image(), origMaskImg);
        QVERIFY(!ll->effects[1].mask.has_value());

        const QImage afterLoad = Renderer::renderFrame(*loaded, 0, 1.0, false);
        QCOMPARE(afterLoad, beforeSave);

        // Verify effect remains editable after reopening into a Document.
        Document reopenedDoc;
        reopenedDoc.resetScene(std::move(loaded));
        Layer *rl = reopenedDoc.currentLayer();
        QVERIFY(rl != nullptr);
        reopenedDoc.modifyLayer(rl->uid, QStringLiteral("Change Tint After Reopen"), [](Layer &x) {
            x.effects[0].params[QStringLiteral("color")] = QColor(20, 215, 20);
        });
        QImage editedAfterReopen = renderStageImage(reopenedDoc.scene(), 0, false);
        QVERIFY(isRed(stagePixel(editedAfterReopen, -40, 0)));
        QVERIFY(isGreen(stagePixel(editedAfterReopen, 45, 0)));

        // Compatibility with older files: strip "mask" from effect 0 in JSON and load.
        QJsonObject legacyJson = rootJson;
        QJsonObject legacySceneObj = legacyJson.value(QStringLiteral("scene")).toObject();
        QJsonArray legacyLayers = legacySceneObj.value(QStringLiteral("layers")).toArray();
        QJsonObject layer0 = legacyLayers[0].toObject();
        QJsonArray legacyFx = layer0.value(QStringLiteral("effects")).toArray();
        QJsonObject legacyFx0 = legacyFx[0].toObject();
        legacyFx0.remove(QStringLiteral("mask"));
        legacyFx[0] = legacyFx0;
        layer0[QStringLiteral("effects")] = legacyFx;
        legacyLayers[0] = layer0;
        legacySceneObj[QStringLiteral("layers")] = legacyLayers;
        legacyJson[QStringLiteral("scene")] = legacySceneObj;

        auto legacyScene = io::sceneFromJson(legacyJson, &err);
        QVERIFY2(legacyScene != nullptr, qPrintable(err));
        Layer *oldLayer = legacyScene->layersInOrder().first();
        QCOMPARE(oldLayer->effects.size(), 2);
        QVERIFY(!oldLayer->effects[0].mask.has_value());
        // Without a mask, Tint applies to the entire layer (left and right both blue).
        QImage legacyImg = renderStageImage(*legacyScene, 0, false);
        QVERIFY(isBlue(stagePixel(legacyImg, -40, 0)));
        QVERIFY(isBlue(stagePixel(legacyImg, 45, 0)));
    }

    void removedFilterMaskDuringStroke()
    {
        Document doc;
        setupSmallStage(doc);
        Layer *l = doc.currentLayer();
        l->mask.emplace();
        l->effects.append(LayerEffect::create(LayerEffect::Type::Tint));
        for (bool cancel : { false, true }) {
            l->effects[0].mask.emplace();
            doc.setEditingEffectMask(0);
            DrawingEdit edit(&doc);
            QVERIFY(edit.begin());
            QCOMPARE(&edit.art(), &l->effects[0].mask->art);
            const int count = doc.undoStack()->count();
            l->effects[0].mask.reset();
            QVERIFY(&edit.art() != &l->mask->art);
            if (cancel)
                edit.cancel();
            else
                edit.commit(QStringLiteral("Paint"));
            QVERIFY(!l->effects[0].mask);
            QCOMPARE(doc.undoStack()->count(), count);
        }
    }

    void resizeNestedMasks()
    {
        Document doc;
        doc.setSceneSettings(100, 80, 24, 12, Qt::white);
        auto *group = doc.addLayer(LayerType::Group);
        auto *l = doc.addLayer(LayerType::Drawing, {}, group->uid);
        for (bool linked : { false, true }) {
            auto e = LayerEffect::create(LayerEffect::Type::LiquidShapes);
            e.mask.emplace();
            e.mask->linked = linked;
            e.mask->enabled = linked; // Disabled coverage must also stay aligned.
            auto &b = e.mask->art.bitmap;
            b.origin = { 5, 6 };
            b.setImage(QImage(10, 12, QImage::Format_ARGB32_Premultiplied));
            b.edit().fill(Qt::black);
            l->effects.append(e);
        }
        auto bitmap = [&](int i) { return l->effects.at(i).mask->art.bitmap; };
        QVERIFY(canvasSize::resize(doc, { 160, 120 }, { 0, 0 }).isEmpty());
        QCOMPARE(bitmap(0).origin, QPointF(-25, -14));
        QCOMPARE(bitmap(1).origin, QPointF(5, 6));
        QVERIFY(canvasSize::resample(doc, 320).isEmpty());
        QCOMPARE(bitmap(0).origin, QPointF(-50, -28));
        QCOMPARE(bitmap(1).origin, QPointF(10, 12));
        QCOMPARE(bitmap(1).size(), QSize(20, 24));
        doc.undoStack()->undo();
        doc.undoStack()->undo();
        QCOMPARE(bitmap(0).origin, QPointF(5, 6));
        QCOMPARE(bitmap(1).size(), QSize(10, 12));
    }

    void effectsPanelAndCommands()
    {
        Document doc;
        setupSmallStage(doc);
        Layer *l = doc.currentLayer();
        QVERIFY(l != nullptr);

        AppContext ctx;
        ctx.doc = &doc;
        EffectsPanel panel(ctx);
        panel.addEffect(LayerEffect::Type::Tint);
        panel.addEffect(LayerEffect::Type::Blur);
        QCoreApplication::processEvents();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QCOMPARE(l->effects.size(), 2);

        // Add filter mask on effect 0 via EffectsPanel helper and let scheduled rebuild run.
        panel.addFilterMask(0, false);
        QCoreApplication::processEvents();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QVERIFY(l->effects[0].mask.has_value());
        QCOMPARE(doc.editingEffectMask(), 0);
        auto paintButtons = panel.findChildren<QToolButton *>(QStringLiteral("effectMaskPaintBtn"));
        auto menuButtons = panel.findChildren<QToolButton *>(QStringLiteral("effectMaskMenuBtn"));
        QCOMPARE(paintButtons.size(), 1);
        QVERIFY(paintButtons.first()->isChecked());
        QCOMPARE(menuButtons.size(), 2);

        // Moving effect 0 -> 1 keeps editingEffectMask tracking the moved effect.
        panel.moveEffect(0, 1);
        QCOMPARE(doc.editingEffectMask(), 1);
        QVERIFY(l->effects[1].mask.has_value());

        // Removing effect 1 clears editingEffectMask cleanly.
        panel.removeEffect(1);
        QCOMPARE(doc.editingEffectMask(), -1);
        QCOMPARE(l->effects.size(), 1);

        // Verify Layer/Filter Mask commands are registered and functional.
        const QVector<CommandInfo> cmds = CommandRegistry::commands();
        const QStringList ids = {
            QStringLiteral("layer.filterMask.addHideAll"),
            QStringLiteral("layer.filterMask.addRevealAll"),
            QStringLiteral("layer.filterMask.fromSelection"),
            QStringLiteral("layer.filterMask.edit"),
            QStringLiteral("layer.filterMask.enabled"),
            QStringLiteral("layer.filterMask.linked"),
            QStringLiteral("layer.filterMask.invert"),
            QStringLiteral("layer.filterMask.delete"),
        };
        for (const QString &id : ids)
            QVERIFY2(findCommand(cmds, id) != nullptr,
                qPrintable(QStringLiteral("Missing command: ") + id));

        const CommandInfo *addCmd = findCommand(cmds, QStringLiteral("layer.filterMask.addHideAll"));
        QVERIFY(addCmd->enabled && addCmd->enabled(ctx));
        addCmd->run(ctx);
        QVERIFY(l->effects[0].mask.has_value());
        QCOMPARE(doc.editingEffectMask(), 0);

        l->mask.emplace();
        const auto *layerEdit = findCommand(cmds, QStringLiteral("layer.editMask"));
        QVERIFY(layerEdit && layerEdit->checked && !layerEdit->checked(ctx));
        layerEdit->run(ctx);
        QVERIFY(layerEdit->checked(ctx));
        QCOMPARE(doc.editingEffectMask(), -1);
        QCOMPARE(doc.activeEditedMask(), &*l->mask);
        doc.setEditingEffectMask(0);
        QVERIFY(!layerEdit->checked(ctx));
        QCOMPARE(doc.activeEditedMask(), &*l->effects[0].mask);

        const CommandInfo *toggleEn = findCommand(cmds, QStringLiteral("layer.filterMask.enabled"));
        QVERIFY(toggleEn->checked && toggleEn->checked(ctx));
        toggleEn->run(ctx);
        QVERIFY(!l->effects[0].mask->enabled);
        QVERIFY(!toggleEn->checked(ctx));

        const CommandInfo *delCmd = findCommand(cmds, QStringLiteral("layer.filterMask.delete"));
        delCmd->run(ctx);
        QVERIFY(!l->effects[0].mask.has_value());
        QCOMPARE(doc.editingEffectMask(), -1);
    }
};

QTEST_MAIN(TestFilterMask)
#include "tst_filter_mask.moc"
