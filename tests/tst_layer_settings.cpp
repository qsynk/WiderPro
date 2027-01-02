// Clip Studio-style layer settings (roadmap G1-G5): clip to layer below,
// layer masks, lock transparent pixels, draft layers; their file format,
// undo, and the canvas caches that must keep them whole.

#include "canvas/CanvasView.h"
#include "canvas/LayerRunCache.h"
#include "core/Document.h"
#include "io/ProjectIO.h"
#include "render/AlphaLock.h"
#include "render/Renderer.h"
#include "render/brush/RasterBrushStroke.h"
#include "tools/ToolSupport.h"

#include <QPainter>
#include <QScopeGuard>
#include <QTest>
#include <QUndoStack>

using namespace wp;

namespace {

// A 200 x 100 camera centred on the stage origin: stage (x, y) is pixel
// (x + 100, y + 50) of a frame rendered at scale 1.
void smallCamera(Document &doc)
{
    doc.scene().width = 200;
    doc.scene().height = 100;
    doc.notifyLayersChanged();
}

QColor at(const QImage &img, double x, double y)
{
    return img.pixelColor(int(x + 100), int(y + 50));
}

QImage frame(const Document &doc, int f = 0)
{
    return Renderer::renderFrame(doc.scene(), f, 1.0, true)
        .convertToFormat(QImage::Format_ARGB32);
}

// A drawing layer showing a solid bitmap rectangle (stage coordinates) on
// every frame. Added above the current layer, which it becomes.
Layer *solidLayer(Document &doc, const QRectF &rect, const QColor &color, Uid parent = 0)
{
    Layer *l = doc.addLayer(LayerType::Drawing, {}, parent);
    doc.setCurrentLayer(l->uid);
    const QString name = doc.createDrawing(l->uid, 0);
    doc.exposeDrawing(l->uid, 0, doc.scene().frameCount - 1, name);
    BitmapCanvas &b = l->findDrawing(name)->layer(ArtLayer::Colour).bitmap;
    b.setImage(QImage(rect.size().toSize(), QImage::Format_ARGB32_Premultiplied));
    b.edit().fill(color);
    b.origin = rect.topLeft();
    b.scale = 1.0;
    doc.notifyLayersChanged();
    return l;
}

// Marks `rect` (mask coordinates) on a mask bitmap.
void markMask(LayerMask &m, const QRectF &rect)
{
    BitmapCanvas &b = m.art.bitmap;
    QVERIFY(b.ensureCovers(rect));
    QPainter p(&b.edit());
    p.fillRect(QRectF(b.toPixel(rect.topLeft()), rect.size() / b.scale), Qt::white);
}

bool near(int a, int b, int tolerance = 3)
{
    return std::abs(a - b) <= tolerance;
}

} // namespace

class TestLayerSettings : public QObject {
    Q_OBJECT

private slots:
    void clipToBelowDrawsOnlyOverTheBase()
    {
        Document doc;
        smallCamera(doc);
        Layer *base = solidLayer(doc, QRectF(-50, -25, 50, 50), Qt::red);
        Layer *clipped = solidLayer(doc, QRectF(-100, -50, 200, 100), Qt::blue);
        clipped->clipToBelow = true;
        doc.notifyLayersChanged();
        QCOMPARE(clipped->clipBase(), base);
        QVERIFY(base->isClipBase());

        QImage img = frame(doc);
        QCOMPARE(at(img, -25, 0), QColor(Qt::blue)); // Over the base
        QCOMPARE(at(img, 50, 0).alpha(), 0); // Outside it: nothing

        // The base's opacity applies to the whole group.
        base->transform.channel(Channel::Opacity).setValue(0, 50, false);
        img = frame(doc);
        QVERIFY(near(at(img, -25, 0).alpha(), 128));
        QCOMPARE(at(img, -25, 0).blue(), 255);
        base->transform.channel(Channel::Opacity).setValue(0, 100, false);

        // A hidden base hides what is clipped to it.
        base->visible = false;
        img = frame(doc);
        QCOMPARE(at(img, -25, 0).alpha(), 0);
        base->visible = true;

        // Unclipped again: the blue layer covers everything.
        clipped->clipToBelow = false;
        img = frame(doc);
        QCOMPARE(at(img, 50, 0), QColor(Qt::blue));
    }

    void clippedLayersStackAndKeepTheirBlendModes()
    {
        Document doc;
        smallCamera(doc);
        solidLayer(doc, QRectF(-50, -25, 100, 50), QColor(200, 200, 200));
        Layer *shade = solidLayer(doc, QRectF(-100, -50, 100, 100), QColor(128, 128, 128));
        shade->clipToBelow = true;
        shade->blend = BlendMode::Multiply;
        Layer *light = solidLayer(doc, QRectF(30, -50, 70, 100), Qt::white);
        light->clipToBelow = true; // Second clipped layer: same base
        doc.notifyLayersChanged();
        QCOMPARE(light->clipBase(), shade->clipBase());
        const QImage img = frame(doc);
        QVERIFY(near(at(img, -25, 0).red(), 200 * 128 / 255)); // Multiplied
        QCOMPARE(at(img, 25, 0), QColor(200, 200, 200)); // Base only
        QCOMPARE(at(img, 40, 0), QColor(Qt::white)); // Light, inside the base
        QCOMPARE(at(img, 70, 0).alpha(), 0); // Light, outside the base
        QCOMPARE(at(img, -75, 0).alpha(), 0); // Shade, outside the base
    }

    void clippedAdjustmentChangesOnlyItsBase()
    {
        Document doc;
        smallCamera(doc);
        solidLayer(doc, QRectF(10, -25, 50, 50), Qt::green); // Not clipped
        Layer *base = solidLayer(doc, QRectF(-60, -25, 50, 50), Qt::red);
        Layer *adj = doc.addLayer(LayerType::Adjustment, {}, 0);
        LayerEffect tint = LayerEffect::create(LayerEffect::Type::Tint);
        tint.params["color"] = QColor(Qt::blue);
        tint.params["amount"] = 1.0;
        adj->effects = { tint };
        adj->clipToBelow = true;
        doc.notifyLayersChanged();
        QCOMPARE(adj->clipBase(), base);
        const QImage img = frame(doc);
        const QColor tinted = at(img, -35, 0);
        QVERIFY2(tinted.blue() > 200 && tinted.red() < 60, qPrintable(tinted.name()));
        QCOMPARE(at(img, 35, 0), QColor(Qt::green)); // Untouched
        QCOMPARE(at(img, 0, 40).alpha(), 0); // The adjustment adds no pixels
    }

    void masksHideAndReveal()
    {
        Document doc;
        smallCamera(doc);
        Layer *l = solidLayer(doc, QRectF(-100, -50, 200, 100), Qt::red);
        LayerMask m;
        m.fill(true); // Reveal all
        markMask(m, QRectF(-100, -50, 100, 100)); // Marks hide the left half
        l->mask = m;
        doc.notifyLayersChanged();
        QImage img = frame(doc);
        QCOMPARE(at(img, -50, 0).alpha(), 0);
        QCOMPARE(at(img, 50, 0), QColor(Qt::red));
        QCOMPARE(m.coverageAt(QPointF(-50, 0)), 0.0);
        QCOMPARE(m.coverageAt(QPointF(50, 0)), 1.0);
        QCOMPARE(m.coverageAt(QPointF(5000, 0)), 1.0); // Outside the bitmap

        l->mask->invert(); // Marks now reveal: only the left half shows
        img = frame(doc);
        QCOMPARE(at(img, -50, 0), QColor(Qt::red));
        QCOMPARE(at(img, 50, 0).alpha(), 0);

        l->mask->enabled = false;
        img = frame(doc);
        QCOMPARE(at(img, 50, 0), QColor(Qt::red));

        l->mask->enabled = true;
        l->mask->fill(false); // Hide all
        QCOMPARE(frame(doc).pixelColor(150, 50).alpha(), 0);
        QCOMPARE(frame(doc).pixelColor(50, 50).alpha(), 0);
    }

    void linkedMasksFollowTheLayer()
    {
        Document doc;
        smallCamera(doc);
        Layer *l = solidLayer(doc, QRectF(-200, -50, 400, 100), Qt::red);
        LayerMask m;
        markMask(m, QRectF(-20, -50, 40, 100)); // Hides x in [-20, 20)
        l->mask = m;
        l->transform.channel(Channel::PosX).setValue(0, 50, false);
        doc.notifyLayersChanged();
        QImage img = frame(doc);
        QCOMPARE(at(img, 0, 0), QColor(Qt::red)); // The hidden band moved right
        QCOMPARE(at(img, 50, 0).alpha(), 0);
        l->mask->linked = false; // Stays where it is on the stage
        img = frame(doc);
        QCOMPARE(at(img, 0, 0).alpha(), 0);
        QCOMPARE(at(img, 50, 0), QColor(Qt::red));
    }

    void maskEditsAreUndoable()
    {
        Document doc;
        smallCamera(doc);
        Layer *l = solidLayer(doc, QRectF(-100, -50, 200, 100), Qt::red);
        doc.setEditingMask(true);
        QVERIFY(!doc.editingMask()); // No mask yet
        doc.modifyLayer(l->uid, QStringLiteral("Add mask"), [](Layer &x) { x.mask = LayerMask(); });
        doc.setEditingMask(true);
        QVERIFY(doc.editingMask());

        DrawingEdit edit(&doc);
        QVERIFY(edit.begin());
        QVERIFY(edit.isMaskEdit());
        QCOMPARE(edit.artMode(), ArtMode::Bitmap);
        QVERIFY(edit.maskInvertsPaint()); // Reveal-all mask: painting hides
        markMask(*l->mask, QRectF(0, -50, 100, 100));
        edit.touch();
        edit.commit(QStringLiteral("Hide"));
        QCOMPARE(frame(doc).pixelColor(150, 50).alpha(), 0);
        QCOMPARE(l->drawingAt(0)->layer(ArtLayer::Colour).bitmap.image().pixelColor(150, 50),
            QColor(Qt::red)); // The art itself is untouched

        doc.undoStack()->undo();
        QVERIFY(l->mask && l->mask->art.bitmap.isNull());
        QCOMPARE(frame(doc).pixelColor(150, 50), QColor(Qt::red));
        doc.undoStack()->redo();
        QCOMPARE(frame(doc).pixelColor(150, 50).alpha(), 0);

        // A cancelled edit leaves the mask as it was.
        QVERIFY(edit.begin());
        l->mask->fill(false);
        edit.cancel();
        QCOMPARE(l->mask->outsideVisible, true);

        // Mask editing belongs to one layer.
        Layer *other = solidLayer(doc, QRectF(0, 0, 10, 10), Qt::blue);
        QVERIFY(!doc.editingMask());
        QCOMPARE(doc.currentLayer(), other);
    }

    void lockAlphaKeepsTransparentPixels()
    {
        BitmapCanvas canvas;
        canvas.setImage(QImage(100, 40, QImage::Format_ARGB32_Premultiplied));
        canvas.edit().fill(Qt::transparent);
        {
            QPainter p(&canvas.edit());
            p.fillRect(0, 0, 50, 40, Qt::red); // Left half painted
        }
        BrushPreset pen = BrushPreset::defaultPen();
        pen.size = 30;
        RasterBrushStroke stroke(pen, Qt::blue, 1.0);
        stroke.setLockAlpha(true);
        PenSample s;
        s.pos = QPointF(5, 20);
        s.pressure = 1.0;
        stroke.begin(canvas, s);
        for (int x = 10; x <= 95; x += 5) {
            s.pos = QPointF(x, 20);
            s.timeMs += 8;
            stroke.add(s);
        }
        stroke.end();
        // The canvas may have grown: sample through its own coordinates.
        auto px = [&](double x, double y) {
            const QPointF p = canvas.toPixel(QPointF(x, y));
            return canvas.image().pixelColor(int(p.x()), int(p.y()));
        };
        QCOMPARE(px(25, 20).alpha(), 255);
        QVERIFY(px(25, 20).blue() > 200); // Recoloured in place
        for (int x = 50; x < 100; ++x)
            QCOMPARE(px(x, 20).alpha(), 0); // Never painted outside
        for (int x = -10; x < 0; ++x)
            QCOMPARE(px(x, 20).alpha(), 0);

        // Erasing cannot change alpha either.
        BrushPreset eraser = pen;
        eraser.blend = BrushBlend::Erase;
        RasterBrushStroke erase(eraser, Qt::black, 1.0);
        erase.setLockAlpha(true);
        s.pos = QPointF(25, 20);
        erase.begin(canvas, s);
        erase.end();
        QCOMPARE(px(25, 20).alpha(), 255);
    }

    void lockAlphaAppliesToEveryBitmapEdit()
    {
        Document doc;
        smallCamera(doc);
        Layer *l = solidLayer(doc, QRectF(-50, -25, 50, 50), Qt::red);
        l->lockAlpha = true;
        doc.setCurrentArtLayer(ArtLayer::Colour); // Where solidLayer() paints
        DrawingEdit edit(&doc);
        QVERIFY(edit.begin());
        QVERIFY(edit.locksAlpha());
        BitmapCanvas &b = edit.art().bitmap;
        QVERIFY(b.ensureCovers(QRectF(-100, -50, 200, 100)));
        {
            QPainter p(&b.edit()); // A tool painting everywhere (a fill, a shape...)
            p.fillRect(b.rect(), Qt::blue);
        }
        edit.commit(QStringLiteral("Fill"));
        const QImage img = frame(doc);
        QCOMPARE(at(img, -25, 0), QColor(Qt::blue));
        QCOMPARE(at(img, 25, 0).alpha(), 0);
        QCOMPARE(at(img, -75, 0).alpha(), 0);
    }

    void restoreAlphaScalesColour()
    {
        QImage target(2, 1, QImage::Format_ARGB32_Premultiplied);
        QImage ref(2, 1, QImage::Format_ARGB32_Premultiplied);
        target.setPixel(0, 0, qRgba(200, 0, 0, 200));
        target.setPixel(1, 0, qRgba(0, 0, 0, 0));
        ref.setPixel(0, 0, qRgba(100, 100, 100, 100));
        ref.setPixel(1, 0, qRgba(0, 80, 0, 80));
        restoreAlpha(target, ref);
        QCOMPARE(qAlpha(target.pixel(0, 0)), 100);
        QCOMPARE(qRed(target.pixel(0, 0)), 100); // Same colour, less alpha
        QCOMPARE(target.pixel(1, 0), ref.pixel(1, 0)); // Lost pixel restored
    }

    void draftLayersAreLeftOutOfOutput()
    {
        Document doc;
        smallCamera(doc);
        Layer *l = solidLayer(doc, QRectF(-100, -50, 200, 100), Qt::red);
        l->draft = true;
        QImage view(200, 100, QImage::Format_ARGB32_Premultiplied);
        auto draw = [&](bool output) {
            view.fill(Qt::transparent);
            QPainter p(&view);
            p.translate(100, 50);
            Renderer::Options o;
            o.drawBackground = false;
            o.output = output;
            Renderer::drawStage(p, doc.scene(), 0, o);
            p.end();
            return view.pixelColor(100, 50);
        };
        QCOMPARE(draw(false), QColor(Qt::red)); // Shown while working
        QCOMPARE(draw(true).alpha(), 0); // Not exported
    }

    void settingsSurviveSaveAndUndo()
    {
        Document doc;
        Layer *l = solidLayer(doc, QRectF(0, 0, 20, 20), Qt::red);
        doc.modifyLayer(l->uid, QStringLiteral("Settings"), [](Layer &x) {
            x.clipToBelow = true;
            x.lockAlpha = true;
            x.reference = true;
            x.draft = true;
            LayerMask m;
            m.outsideVisible = false;
            m.linked = false;
            m.enabled = false;
            markMask(m, QRectF(0, 0, 8, 8));
            x.mask = m;
        });
        const std::unique_ptr<Layer> back = io::layerFromJson(io::layerToJson(*l));
        QVERIFY(back->clipToBelow && back->lockAlpha && back->reference && back->draft);
        QVERIFY(back->mask);
        QVERIFY(!back->mask->outsideVisible && !back->mask->linked && !back->mask->enabled);
        QCOMPARE(back->mask->coverageAt(QPointF(4, 4)), 1.0);
        QCOMPARE(back->mask->coverageAt(QPointF(12, 12)), 0.0);
        const std::unique_ptr<Layer> copy = l->clone(true);
        QVERIFY(copy->mask && copy->clipToBelow && copy->draft);

        doc.undoStack()->undo();
        QVERIFY(!l->clipToBelow && !l->lockAlpha && !l->reference && !l->draft && !l->mask);
        doc.undoStack()->redo();
        QVERIFY(l->clipToBelow && l->mask);

        // Files without the new keys load with everything off.
        QJsonObject plain = io::layerToJson(*l);
        for (const char *k : { "clipToBelow", "lockAlpha", "reference", "draft", "mask" })
            plain.remove(QLatin1String(k));
        const std::unique_ptr<Layer> old = io::layerFromJson(plain);
        QVERIFY(!old->clipToBelow && !old->lockAlpha && !old->reference && !old->draft && !old->mask);
    }

    void groupOpacityIsAppliedOnce()
    {
        // A group composited on its own (an effect here) used to apply its
        // opacity twice: once through its children, once when compositing.
        Document doc;
        smallCamera(doc);
        Layer *group = doc.addLayer(LayerType::Group, QStringLiteral("G"));
        solidLayer(doc, QRectF(-100, -50, 200, 100), Qt::red, group->uid);
        group->transform.channel(Channel::Opacity).setValue(0, 50, false);
        LayerEffect grade = LayerEffect::create(LayerEffect::Type::ColorAdjust); // Neutral
        group->effects = { grade };
        doc.notifyLayersChanged();
        const int alpha = frame(doc).pixelColor(100, 50).alpha();
        QVERIFY2(near(alpha, 128), qPrintable(QString::number(alpha)));
    }

    void bandRenderingSkipsMasksAndClipGroups()
    {
        Document doc;
        smallCamera(doc);
        Layer *a = solidLayer(doc, QRectF(-50, -25, 50, 50), Qt::red);
        Layer *b = solidLayer(doc, QRectF(-100, -50, 200, 100), Qt::blue);
        Renderer::Options o;
        QVERIFY(Renderer::canRenderInBands(doc.scene(), o));
        b->clipToBelow = true;
        QVERIFY(!Renderer::canRenderInBands(doc.scene(), o));
        b->clipToBelow = false;
        a->mask = LayerMask();
        QVERIFY(!Renderer::canRenderInBands(doc.scene(), o));
    }

    void cachesKeepClipGroupsWhole()
    {
        CanvasView::setCacheVerification(true);
        auto off = qScopeGuard([] { CanvasView::setCacheVerification(false); });
        const int before = CanvasView::cacheMismatches();
        Document doc;
        QVector<Layer *> layers;
        for (int i = 0; i < 24; ++i)
            layers << solidLayer(doc, QRectF(-400 + i * 30, -100 + (i % 5) * 30, 120, 80),
                QColor::fromHsv((i * 37) % 360, 200, 220));
        // Children are front to back: layers[i + 1] sits above layers[i].
        layers[9]->clipToBelow = true; // Clipped to layers[8]
        layers[10]->clipToBelow = true;
        LayerMask m;
        markMask(m, QRectF(-300, -200, 200, 400));
        layers[15]->mask = m;
        doc.notifyLayersChanged();

        LayerRunCache probe;
        for (const LayerRunCache::Leaf &leaf : probe.leaves(doc)) {
            if (leaf.layer == layers[8] || leaf.layer == layers[9] || leaf.layer == layers[10])
                QVERIFY(!leaf.cacheable);
            if (leaf.layer == layers[15])
                QVERIFY(leaf.cacheable); // A mask only changes the layer's own pixels
        }

        CanvasView canvas(&doc);
        canvas.resize(600, 400);
        for (Layer *current : { layers[9], layers[8], layers[15], layers[20], layers[3] }) {
            doc.setCurrentLayer(current->uid);
            (void)canvas.grab();
        }
        // Clipping a layer changes its base too, though only the clipped
        // layer's change is announced.
        layers[12]->clipToBelow = true;
        doc.notifyLayerChanged(layers[12]->uid);
        (void)canvas.grab();
        layers[12]->clipToBelow = false;
        doc.notifyLayerChanged(layers[12]->uid);
        (void)canvas.grab();
        doc.setCurrentFrame(1);
        (void)canvas.grab();
        QCOMPARE(CanvasView::cacheMismatches(), before);
    }
};

QTEST_MAIN(TestLayerSettings)
#include "tst_layer_settings.moc"
