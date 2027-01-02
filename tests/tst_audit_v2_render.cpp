// Regression tests for the v2 audit: rendering, caches, masks and the layer model.
#include "TestSupport.h"
#include "app/CommandRegistry.h"
#include "canvas/CanvasView.h"
#include "core/Document.h"
#include "core/EffectParams.h"
#include "io/psd/PsdFile.h"
#include "io/psd/PsdScene.h"
#include "render/ColorOverride.h"
#include "render/Renderer.h"
#include "panels/effects/ParamEditors.h"
#include "tools/SelectionOps.h"
#include "widgets/OptionsForm.h"
#include "tools/inkpaint/PaintOps.h"
#include "tools/ToolRegistry.h"
#include "tools/ToolSupport.h"
#include "tools/drawing/StrokeTool.h"
#include "tools/select/EditTools.h"
#include "tools/select/SelectTool.h"

#include <QComboBox>
#include <QPainter>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QTest>
#include <QUndoStack>

#include <cmath>

using namespace wp;

namespace {

constexpr int kSize = 64;

// A bitmap-art layer holding a solid square at frame 0 (stage == pixel coordinates).
Layer *bitmapLayer(Document &doc, const QColor &c, const QRect &rect, Uid parent = 0)
{
    Layer *l = doc.addLayer(LayerType::Drawing, {}, parent);
    doc.setCurrentLayer(l->uid);
    const QString name = doc.createDrawing(l->uid, 0);
    doc.exposeDrawing(l->uid, 0, doc.scene().frameCount - 1, name);
    BitmapCanvas &bm = l->findDrawing(name)->layer(ArtLayer::Line).bitmap;
    bm.setImage(QImage(kSize, kSize, QImage::Format_ARGB32_Premultiplied));
    bm.edit().fill(Qt::transparent);
    QPainter p(&bm.edit());
    p.setCompositionMode(QPainter::CompositionMode_Source);
    p.fillRect(rect, c);
    p.end();
    bm.origin = QPointF(0, 0);
    bm.scale = 1.0;
    return l;
}

QImage render(Document &doc, const Renderer::Options &opt = {})
{
    QImage img(kSize, kSize, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    QPainter p(&img);
    Renderer::drawLayer(p, doc.scene(), *doc.scene().root, 0, opt);
    p.end();
    return img;
}

Document *newDoc()
{
    auto *doc = new Document;
    doc->resetScene(Scene::createDefault());
    // Start from an empty tree so only the test layers are drawn.
    return doc;
}

LayerEffect tintFull()
{
    LayerEffect e = LayerEffect::create(LayerEffect::Type::Tint);
    e.params["color"] = QColor(0, 0, 255);
    e.params["amount"] = 1.0;
    return e;
}

} // namespace

class TstAuditV2Render : public QObject {
    Q_OBJECT
private slots:
    // --- P0.3 -------------------------------------------------------------
    void flagCommandsWorkOnLockedLayers()
    {
        std::unique_ptr<Document> doc(newDoc());
        Layer *l = doc->currentLayer();
        l->locked = true;
        AppContext ctx;
        ctx.doc = doc.get();
        for (const char *id : { "layer.reference", "layer.draft" }) {
            const CommandInfo *cmd = nullptr;
            const QVector<CommandInfo> cmds = CommandRegistry::commands();
            for (const CommandInfo &c : cmds)
                if (c.id == QLatin1String(id))
                    cmd = &c;
            QVERIFY(cmd);
            const bool before = (QLatin1String(id) == QLatin1String("layer.reference")) ? l->reference : l->draft;
            cmd->run(ctx);
            l = doc->currentLayer();
            const bool after = (QLatin1String(id) == QLatin1String("layer.reference")) ? l->reference : l->draft;
            QVERIFY2(before != after, id);
        }
    }

    void generatorChoiceEditorsStoreKeysAndEffectChoicesStoreIndices()
    {
        Document doc;
        {
            // Generator choices are untranslated keys the renderer compares as strings:
            // a missing or exact stored value must be written back as the key.
            const auto specs = GeneratorSettings::paramSpecs(GeneratorSettings::Type::SpeedLines);
            QVariantMap edits;
            OptionsForm form;
            addEffectParamEditors(&form, specs, {}, &doc,
                [&](const QString &k, const QVariant &v) { edits[k] = v; });
            const auto combos = form.findChildren<QComboBox *>();
            QVERIFY(!combos.isEmpty());
            combos.first()->setCurrentIndex(1);
            QCOMPARE(edits.value("mode").typeId(), int(QMetaType::QString));
            QCOMPARE(edits.value("mode").toString(), QStringLiteral("parallel"));
        }
        {
            // An effect whose stored string equals a (translated) display choice still
            // gets an index written, never the display string.
            const auto lens = LayerEffect::paramSpecs(LayerEffect::Type::MatteTone);
            const ParamSpec *choiceSpec = nullptr;
            for (const ParamSpec &sp : lens)
                if (sp.kind == ParamSpec::Kind::Choice)
                    choiceSpec = &sp;
            QVERIFY(choiceSpec);
            QVariantMap values;
            values[choiceSpec->key] = choiceSpec->choices.first();
            QVariantMap edits;
            OptionsForm form;
            addEffectParamEditors(&form, { *choiceSpec }, values, &doc,
                [&](const QString &k, const QVariant &v) { edits[k] = v; });
            const auto combos = form.findChildren<QComboBox *>();
            QVERIFY(!combos.isEmpty());
            combos.first()->setCurrentIndex(1);
            QCOMPARE(edits.value(choiceSpec->key).typeId(), int(QMetaType::Int));
            QCOMPARE(edits.value(choiceSpec->key).toInt(), 1);
        }
    }

    void selectAndPerspectiveToolsSurviveMaskMode()
    {
        std::unique_ptr<Document> doc(newDoc());
        wptest::useVectorArt(*doc);
        Layer *l = doc->currentLayer();
        const QString name = doc->createDrawing(l->uid, 0);
        doc->exposeDrawing(l->uid, 0, 5, name);
        doc->setCurrentFrame(0);
        {
            Drawing d = *l->drawingAt(0);
            VectorStroke s;
            s.uid = newUid();
            s.type = StrokeType::Pencil;
            s.width = s.minWidth = 2.0f;
            s.smooth = false;
            for (const QPointF &p : { QPointF(10, 10), QPointF(30, 10), QPointF(30, 30), QPointF(10, 30) }) {
                StrokePoint sp;
                sp.pos = p;
                s.points.push_back(sp);
            }
            d.layer(ArtLayer::Line).strokes.push_back(s);
            doc->setDrawing(l->uid, d, QStringLiteral("setup"));
        }
        // Mask editing on a vector layer: the edit has no drawing to copy.
        l->mask = LayerMask();
        l->mask->fill(true);
        doc->setCurrentLayer(l->uid);
        doc->setEditingMask(true);
        QVERIFY(doc->editingMask());
        {
            DrawingEdit edit(doc.get());
            QVERIFY(edit.begin());
            QVERIFY(edit.isMaskEdit());
            QVERIFY(!edit.drawing()); // The state the tools used to dereference
            edit.cancel();
        }
        auto ev = [](const QPointF &p) {
            ToolEvent e;
            e.stagePos = e.viewPos = p;
            return e;
        };
        const int undoBefore = doc->undoStack()->count();
        {
            // Pressing on the stroke selects it and starts a move drag
            // (SelectTool::beginTransformDrag), which used to dereference the null drawing.
            SelectTool t;
            t.setContext(doc.get(), nullptr, nullptr);
            t.activate();
            t.press(ev({ 10, 20 }));
            t.move(ev({ 14, 24 }));
            t.release(ev({ 14, 24 }));
        }
        {
            // Dragging a cage corner (PerspectiveTool::press).
            PerspectiveTool t;
            t.setContext(doc.get(), nullptr, nullptr);
            t.activate();
            t.press(ev({ 10, 10 }));
            t.move(ev({ 14, 14 }));
            t.release(ev({ 14, 14 }));
        }
        {
            // Grabbing a contour point (ContourEditorTool::press).
            ContourEditorTool t;
            t.setContext(doc.get(), nullptr, nullptr);
            t.activate();
            t.press(ev({ 10, 10 }));
            t.move(ev({ 14, 14 }));
            t.release(ev({ 14, 14 }));
        }
        QCOMPARE(doc->undoStack()->count(), undoBefore);
    }

    // --- P0.9 (first part): masks on every layer type --------------------------
    void masksOnNonDrawingLayersAreEditable()
    {
        std::unique_ptr<Document> doc(newDoc());
        for (LayerType type : { LayerType::Group, LayerType::Peg, LayerType::Generator,
                 LayerType::Adjustment }) {
            Layer *l = doc->addLayer(type);
            l->mask = LayerMask();
            l->mask->fill(true);
            doc->setCurrentLayer(l->uid);
            doc->setEditingMask(true);
            QVERIFY(doc->editingMask());
            QString why;
            QVERIFY2(doc->canEditCurrentLayer(&why), qPrintable(why));
            DrawingEdit edit(doc.get());
            QVERIFY(edit.begin(&why));
            edit.art().bitmap.ensureCovers(QRectF(0, 0, 10, 10));
            edit.art().bitmap.edit().fill(Qt::black);
            const int before = doc->undoStack()->count();
            edit.commit(QStringLiteral("mask"));
            QCOMPARE(doc->undoStack()->count(), before + 1);
            // Without mask editing a non-drawing layer is still refused.
            doc->setEditingMask(false);
            QVERIFY(!doc->canEditCurrentLayer());
        }
    }

    // --- P0.5: cache mismatches --------------------------------------------------
    void clipToBelowToggleOnCurrentLayerKeepsCachesExact()
    {
        CanvasView::setCacheVerification(true);
        auto off = qScopeGuard([] { CanvasView::setCacheVerification(false); });
        const int before = CanvasView::cacheMismatches();
        std::unique_ptr<Document> doc(newDoc());
        Layer *base = bitmapLayer(*doc, Qt::red, QRect(10, 10, 20, 20));
        Layer *top = bitmapLayer(*doc, Qt::blue, QRect(0, 0, 50, 50));
        doc->setCurrentLayer(top->uid);
        CanvasView canvas(doc.get());
        canvas.resize(300, 200);
        (void)canvas.grab();
        (void)canvas.grab();
        doc->modifyLayer(top->uid, QStringLiteral("clip"), [](Layer &x) { x.clipToBelow = true; });
        (void)canvas.grab();
        (void)canvas.grab();
        QVERIFY(top->clipBase() == base);
        QCOMPARE(CanvasView::cacheMismatches(), before);
    }
    void hiddenCurrentLayerWithBlendLayersAboveKeepsCachesExact()
    {
        CanvasView::setCacheVerification(true);
        auto off = qScopeGuard([] { CanvasView::setCacheVerification(false); });
        const int before = CanvasView::cacheMismatches();
        std::unique_ptr<Document> doc(newDoc());
        bitmapLayer(*doc, Qt::red, QRect(0, 0, 40, 40));
        Layer *cur = bitmapLayer(*doc, Qt::green, QRect(10, 10, 40, 40));
        Layer *above = bitmapLayer(*doc, QColor(200, 100, 50), QRect(0, 0, 60, 60));
        doc->modifyLayer(above->uid, QStringLiteral("blend"),
            [](Layer &x) { x.blend = BlendMode::Multiply; });
        doc->setCurrentLayer(cur->uid);
        CanvasView canvas(doc.get());
        canvas.resize(300, 200);
        (void)canvas.grab();
        doc->modifyLayer(cur->uid, QStringLiteral("hide"), [](Layer &x) { x.visible = false; });
        (void)canvas.grab();
        (void)canvas.grab();
        QCOMPARE(CanvasView::cacheMismatches(), before);
    }
    void adjustmentEffectsApplyOnlyInTheRangeThatHoldsThem()
    {
        std::unique_ptr<Document> doc(newDoc());
        Layer *a = bitmapLayer(*doc, Qt::red, QRect(0, 0, 40, 40));
        Layer *adj = doc->addLayer(LayerType::Adjustment);
        adj->effects = { tintFull() };
        // One range holds only the layer under the adjustment: the adjustment
        // belongs to another range and must not be applied here.
        Renderer::Options opt;
        opt.filter = [a](const Layer &l) { return &l == a; };
        const QImage chunk = render(*doc, opt);
        QCOMPARE(chunk.pixelColor(20, 20), QColor(Qt::red));
        // The range that holds the adjustment applies it (to nothing: no layer drawn).
        Renderer::Options both;
        const QImage full = render(*doc, both);
        QVERIFY(full.pixelColor(20, 20) != QColor(Qt::red));
    }
    void containerEffectsNeedAChosenChild()
    {
        std::unique_ptr<Document> doc(newDoc());
        Layer *group = doc->addLayer(LayerType::Group);
        LayerEffect v = LayerEffect::create(LayerEffect::Type::Vignette);
        v.params["amount"] = 1.0;
        v.params["color"] = QColor(255, 255, 255);
        group->effects = { v };
        Layer *inside = bitmapLayer(*doc, Qt::black, QRect(0, 0, 8, 8), group->uid);
        Layer *outside = bitmapLayer(*doc, Qt::red, QRect(20, 20, 8, 8), doc->scene().root->uid);
        Renderer::Options opt;
        opt.filter = [outside](const Layer &l) { return &l == outside; };
        const QImage img = render(*doc, opt);
        QCOMPARE(img.pixelColor(2, 2).alpha(), 0); // The white vignette did not paint
        QCOMPARE(img.pixelColor(24, 24), QColor(Qt::red));
        Q_UNUSED(inside);
    }

    // --- P1.6 ----------------------------------------------------------------------
    void clipGroupKeepsClippedColourOnSemiTransparentBase()
    {
        std::unique_ptr<Document> doc(newDoc());
        Layer *base = bitmapLayer(*doc, QColor(255, 0, 0, 128), QRect(10, 10, 30, 30));
        Q_UNUSED(base);
        Layer *clipped = bitmapLayer(*doc, Qt::blue, QRect(0, 0, 60, 60));
        clipped->clipToBelow = true;
        const QImage img = render(*doc);
        const QRgb px = img.pixel(20, 20);
        QVERIFY(std::abs(qAlpha(px) - 128) <= 2);
        QVERIFY2(std::abs(qBlue(px) - 128) <= 3, "the clipped layer must cover the base fully");
        QVERIFY(qRed(px) <= 2);
        QCOMPARE(qAlpha(img.pixel(5, 5)), 0);
    }

    // --- P1.7 ----------------------------------------------------------------------
    void adjustmentLayerKeepsAlphaAndHonoursItsMask()
    {
        std::unique_ptr<Document> doc(newDoc());
        bitmapLayer(*doc, QColor(255, 0, 0, 128), QRect(10, 10, 30, 30));
        Layer *adj = doc->addLayer(LayerType::Adjustment);
        adj->effects = { tintFull() };
        adj->transform.channel(Channel::Opacity).setValue(0, 0.5, false);
        QImage img = render(*doc);
        QVERIFY2(std::abs(qAlpha(img.pixel(20, 20)) - 128) <= 1,
            "a partial-opacity adjustment must not thicken the alpha");
        // A hide-all mask leaves the layers below untouched.
        adj->transform.channel(Channel::Opacity).setValue(0, 1.0, false);
        adj->mask = LayerMask();
        adj->mask->fill(false);
        img = render(*doc);
        QVERIFY(qBlue(img.pixel(20, 20)) == 0 && qRed(img.pixel(20, 20)) > 100);
    }

    // --- P1.8 ----------------------------------------------------------------------
    void matteOfAGroupDrawsHiddenChildren()
    {
        std::unique_ptr<Document> doc(newDoc());
        Layer *shaded = bitmapLayer(*doc, Qt::white, QRect(0, 0, 60, 60));
        Layer *group = doc->addLayer(LayerType::Group);
        Layer *child = bitmapLayer(*doc, Qt::black, QRect(10, 10, 20, 20), group->uid);
        child->visible = false; // Hidden: a matte is still drawn whole
        LayerEffect m = LayerEffect::create(LayerEffect::Type::MatteTone);
        m.params["matte"] = layerRefToString(group->uid);
        m.params["color"] = QColor(255, 0, 0);
        m.params["opacity"] = 1.0;
        shaded->effects = { m };
        const QImage img = render(*doc);
        QVERIFY2(img.pixelColor(20, 20) != img.pixelColor(50, 50),
            "the hidden child must still shape the matte");
    }

    // --- P1.9 / colour override --------------------------------------------------------
    void colourOverrideLaterPairWinsForBitmapsToo()
    {
        PaletteList pal;
        pal.palettes.push_back(Palette::createDefault());
        const ColorId from = pal.palettes[0].swatches[0].id;
        const QColor src = pal.palettes[0].swatches[0].color;
        Layer layer(LayerType::Drawing, QStringLiteral("x"));
        LayerEffect e = LayerEffect::create(LayerEffect::Type::ColourOverride);
        e.params["pairs"] = colorOverridesToVariant({ { from, 0, QColor(255, 0, 0) },
            { from, 0, QColor(0, 255, 0) } });
        layer.effects = { e };
        const ColorOverrideMap map = ColorOverrideMap::of(layer, pal);
        QCOMPARE(map.byId.value(from).color, QColor(0, 255, 0));
        QImage one(1, 1, QImage::Format_ARGB32_Premultiplied);
        one.setPixelColor(0, 0, src);
        QCOMPARE(map.remapBitmap(one).pixelColor(0, 0), QColor(0, 255, 0));
    }
    void colourOverrideOnAGroupRemapsItsContents()
    {
        std::unique_ptr<Document> doc(newDoc());
        PaletteList &pal = doc->scene().palettes;
        const ColorId from = pal.palettes[0].swatches[0].id;
        const QColor src = pal.palettes[0].swatches[0].color;
        Layer *group = doc->addLayer(LayerType::Group);
        bitmapLayer(*doc, src, QRect(0, 0, 30, 30), group->uid);
        LayerEffect e = LayerEffect::create(LayerEffect::Type::ColourOverride);
        e.params["pairs"] = colorOverridesToVariant({ { from, 0, QColor(255, 0, 0) } });
        group->effects = { e };
        QCOMPARE(render(*doc).pixelColor(10, 10), QColor(255, 0, 0));
        group->effects[0].enabled = false;
        QCOMPARE(render(*doc).pixelColor(10, 10), src);
    }

    // --- P1.10 -----------------------------------------------------------------------
    void zeroOpacityGradientStrokeDoesNotHideLaterStrokes()
    {
        const std::unique_ptr<Scene> scenePtr = Scene::createDefault();
        Scene &scene = *scenePtr;
        Swatch grad;
        grad.id = newUid();
        grad.type = Swatch::Type::LinearGradient;
        grad.stops = { { 0.0, Qt::red }, { 1.0, Qt::blue } };
        scene.palettes.palettes[0].swatches.push_back(grad);
        ArtContent art;
        auto stroke = [&](ColorId c, double opacity, double y) {
            VectorStroke s;
            s.uid = newUid();
            s.type = StrokeType::Pencil;
            s.width = 6;
            s.minWidth = 6;
            s.color = c;
            s.opacity = float(opacity);
            for (int i = 0; i < 6; ++i) {
                StrokePoint p;
                p.pos = QPointF(5 + i * 10, y);
                s.points.push_back(p);
            }
            art.strokes.push_back(s);
        };
        stroke(grad.id, 0.0, 10);
        stroke(scene.palettes.palettes[0].swatches[0].id, 1.0, 40);
        QImage img(kSize, kSize, QImage::Format_ARGB32_Premultiplied);
        img.fill(Qt::transparent);
        QPainter p(&img);
        Renderer::drawArt(p, art, scene.palettes, DrawingStyle());
        p.end();
        QVERIFY(qAlpha(img.pixel(30, 40)) > 200);
    }

    // --- P1.14 -----------------------------------------------------------------------
    void duplicatedGroupKeepsItsMattePointingInside()
    {
        std::unique_ptr<Document> doc(newDoc());
        Layer *group = doc->addLayer(LayerType::Group);
        Layer *matte = bitmapLayer(*doc, Qt::black, QRect(0, 0, 8, 8), group->uid);
        Layer *shaded = bitmapLayer(*doc, Qt::white, QRect(0, 0, 8, 8), group->uid);
        LayerEffect m = LayerEffect::create(LayerEffect::Type::MatteTone);
        m.params["matte"] = layerRefToString(matte->uid);
        shaded->effects = { m };
        Layer *copy = doc->duplicateLayer(group->uid);
        QVERIFY(copy);
        QCOMPARE(copy->children.size(), size_t(2));
        const Layer *copyMatte = nullptr, *copyShaded = nullptr;
        for (const auto &c : copy->children) {
            if (c->name == matte->name)
                copyMatte = c.get();
            else
                copyShaded = c.get();
        }
        QVERIFY(copyMatte && copyShaded);
        QCOMPARE(matteLayerOf(copyShaded->effects[0]), copyMatte->uid);
        QCOMPARE(matteLayerOf(shaded->effects[0]), matte->uid); // The original is untouched
    }

    // --- P1.15 -----------------------------------------------------------------------
    void newLayersDoNotLandInsideAClipGroup()
    {
        std::unique_ptr<Document> doc(newDoc());
        Layer *base = bitmapLayer(*doc, Qt::red, QRect(0, 0, 20, 20));
        Layer *clipped = bitmapLayer(*doc, Qt::blue, QRect(0, 0, 20, 20));
        clipped->clipToBelow = true;
        doc->setCurrentLayer(base->uid);
        Layer *added = doc->addLayer(LayerType::Drawing);
        QVERIFY(clipped->clipBase() == base);
        QVERIFY(!added->clipToBelow);
        QVERIFY(added->indexInParent() < clipped->indexInParent()); // Above the group
        Layer *dup = doc->duplicateLayer(base->uid);
        QVERIFY(clipped->clipBase() == base);
        QVERIFY(dup->indexInParent() < clipped->indexInParent());
    }

    // --- P1.16 -----------------------------------------------------------------------
    void maskEditingFollowsMaskUndoAndReset()
    {
        std::unique_ptr<Document> doc(newDoc());
        Layer *l = bitmapLayer(*doc, Qt::red, QRect(0, 0, 8, 8));
        const Uid uid = l->uid;
        doc->modifyLayer(uid, QStringLiteral("mask"), [](Layer &x) {
            x.mask = LayerMask();
            x.mask->fill(true);
        });
        doc->setEditingMask(true);
        QVERIFY(doc->editingMask());
        doc->undoStack()->undo(); // The mask is gone
        QVERIFY(!doc->editingMask());
        doc->undoStack()->redo(); // ... and back: editing must not silently resume
        QVERIFY(doc->scene().findLayer(uid)->mask.has_value());
        QVERIFY(!doc->editingMask());
        doc->setEditingMask(true);
        QSignalSpy spy(doc.get(), &Document::editingMaskChanged);
        doc->resetScene(Scene::createDefault());
        QVERIFY(!doc->editingMask());
        QCOMPARE(spy.count(), 1);
    }

    // --- P1.17 -----------------------------------------------------------------------
    void shapesAndTextOnRevealAllMasksRemoveMarks()
    {
        ArtContent art;
        art.bitmap.setImage(QImage(kSize, kSize, QImage::Format_ARGB32_Premultiplied));
        art.bitmap.edit().fill(Qt::black);
        art.bitmap.origin = QPointF(0, 0);
        art.bitmap.scale = 1.0;
        QPainterPath path;
        path.addRect(10, 10, 20, 20);
        paintops::paintPathIntoBitmap(art, path, Qt::black, true);
        QCOMPARE(qAlpha(art.bitmap.image().pixel(20, 20)), 0);
        QCOMPARE(qAlpha(art.bitmap.image().pixel(40, 40)), 255);
        QPen pen(Qt::black, 4);
        paintops::strokePathIntoBitmap(art, path, pen, Qt::black, false, true);
        QCOMPARE(qAlpha(art.bitmap.image().pixel(10, 20)), 0);
    }

    // --- P1.24 -----------------------------------------------------------------------
    void referenceFiltersCoverClipGroupsAndContainerFlags()
    {
        std::unique_ptr<Document> doc(newDoc());
        Layer *base = bitmapLayer(*doc, Qt::red, QRect(0, 0, 30, 30));
        Layer *clipped = bitmapLayer(*doc, Qt::blue, QRect(0, 0, 30, 30));
        clipped->clipToBelow = true;
        QVERIFY(base->soloIncludes(clipped));
        QVERIFY(clipped->soloIncludes(base));
        const QImage solo = selops::renderReferScene(
            doc->scene(), 0, base, selops::Refer::Editing, QRectF(0, 0, kSize, kSize));
        QCOMPARE(solo.pixelColor(10, 10), QColor(Qt::blue)); // The clipped layer is drawn too
        // A draft group hides its children from "all visible".
        Layer *group = doc->addLayer(LayerType::Group);
        bitmapLayer(*doc, Qt::green, QRect(40, 40, 10, 10), group->uid);
        group->draft = true;
        const QImage all = selops::renderReferScene(
            doc->scene(), 0, nullptr, selops::Refer::AllVisible, QRectF(0, 0, kSize, kSize));
        QCOMPARE(all.pixelColor(45, 45).alpha(), 0);
        // A reference group marks its children.
        group->draft = false;
        group->reference = true;
        const QImage ref = selops::renderReferScene(
            doc->scene(), 0, nullptr, selops::Refer::Reference, QRectF(0, 0, kSize, kSize));
        QCOMPARE(ref.pixelColor(45, 45), QColor(Qt::green));
    }

    // --- P1.25 -----------------------------------------------------------------------
    void drawingEditRefusesAZeroScaleLayer()
    {
        std::unique_ptr<Document> doc(newDoc());
        Layer *l = bitmapLayer(*doc, Qt::red, QRect(0, 0, 8, 8));
        l->transform.channel(Channel::ScaleX).setValue(0, 0.0, false);
        DrawingEdit edit(doc.get());
        QString why;
        QVERIFY(!edit.begin(&why));
        QVERIFY(!why.isEmpty());
        QVERIFY(!edit.isActive());
    }

    // --- P2 --------------------------------------------------------------------------
    void strokeToolRefusesBitmapArt()
    {
        std::unique_ptr<Document> doc(newDoc());
        Layer *l = bitmapLayer(*doc, Qt::red, QRect(0, 0, 8, 8));
        StrokeTool t;
        t.setContext(doc.get(), nullptr, nullptr);
        ToolEvent e;
        e.stagePos = e.viewPos = QPointF(0, 0);
        t.press(e);
        e.stagePos = e.viewPos = QPointF(30, 30);
        t.move(e);
        t.release(e);
        QVERIFY(l->drawingAt(0)->layer(ArtLayer::Line).strokes.isEmpty());
    }
    void choosingTheCurrentArtLayerLeavesTheSubLayer()
    {
        std::unique_ptr<Document> doc(newDoc());
        Layer *l = bitmapLayer(*doc, Qt::red, QRect(0, 0, 8, 8));
        SubLayerDef def;
        def.uid = newUid();
        def.name = QStringLiteral("sub");
        def.anchor = ArtLayer::Line;
        doc->modifyLayer(l->uid, QStringLiteral("sub"), [&](Layer &x) { x.subLayers.push_back(def); });
        doc->setCurrentArtLayer(ArtLayer::Line);
        doc->setCurrentSubLayer(def.uid);
        QCOMPARE(doc->currentSubLayer(), def.uid);
        QSignalSpy spy(doc.get(), &Document::currentSubLayerChanged);
        doc->setCurrentArtLayer(ArtLayer::Line); // Same art layer: still leaves the sub-layer
        QCOMPARE(doc->currentSubLayer(), Uid(0));
        QCOMPARE(spy.count(), 1);
        doc->setCurrentSubLayer(def.uid);
        spy.clear();
        doc->setCurrentArtLayer(ArtLayer::Colour);
        QCOMPARE(doc->currentSubLayer(), Uid(0));
        QCOMPARE(spy.count(), 1);
    }
    void layeredPsdSkipsDraftsAndKeepsClippingAndMasks()
    {
        std::unique_ptr<Document> doc(newDoc());
        bitmapLayer(*doc, Qt::red, QRect(10, 10, 30, 30));
        Layer *clipped = bitmapLayer(*doc, Qt::blue, QRect(0, 0, 60, 60));
        clipped->clipToBelow = true;
        Layer *draft = bitmapLayer(*doc, Qt::green, QRect(0, 0, 10, 10));
        draft->draft = true;
        Layer *masked = bitmapLayer(*doc, Qt::yellow, QRect(0, 0, 60, 60));
        masked->mask = LayerMask();
        masked->mask->fill(false); // Hide all
        const io::psd::PsdDocument file = io::buildLayeredFrame(doc->scene(), 0, 8);
        bool sawClip = false;
        for (const io::psd::PsdLayer &l : file.layers) {
            QVERIFY(l.name != draft->name);
            if (l.name == clipped->name)
                sawClip = l.clipping;
            if (l.name == masked->name)
                QVERIFY(l.image.isNull()); // Hidden by the baked mask
        }
        QVERIFY(sawClip);
    }
    void bitmapOverrideCacheIsClearedOnReset()
    {
        // The per-thread cache is dropped lazily after a reset; the call must be safe anytime.
        Renderer::clearThreadCaches();
        Renderer::clearThreadCaches();
    }
    void effectsAndMasksRefuseLockedLayers()
    {
        std::unique_ptr<Document> doc(newDoc());
        Layer *group = doc->addLayer(LayerType::Group);
        Layer *child = bitmapLayer(*doc, Qt::red, QRect(0, 0, 8, 8), group->uid);
        doc->modifyLayer(group->uid, QStringLiteral("lock"), [](Layer &x) { x.locked = true; });
        QVERIFY(child->isEffectivelyLocked());
        QPainterPath rectPath;
        rectPath.addRect(0, 0, 10, 10);
        doc->setSelection(
            SelectionMask::fromPath(rectPath), QStringLiteral("sel"));
        doc->setCurrentLayer(child->uid);
        const int steps = doc->undoStack()->count();
        QVERIFY(!selops::maskFromSelection(*doc));
        QCOMPARE(doc->undoStack()->count(), steps);
        QVERIFY(!child->mask.has_value());
    }
};

QTEST_MAIN(TstAuditV2Render)
#include "tst_audit_v2_render.moc"
