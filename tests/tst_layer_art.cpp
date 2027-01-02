#include "app/CommandRegistry.h"
#include "core/Document.h"
#include "io/ProjectIO.h"
#include "io/psd/PsdScene.h"
#include "render/LayerBlend.h"
#include "render/MergeLayers.h"
#include "render/Renderer.h"
#include "tools/drawing/EraserTool.h"

#include <QJsonObject>
#include <QPainter>
#include <QTest>
#include <QUndoStack>

using namespace wp;

namespace {

bool command(Document &doc, const QString &id)
{
    AppContext ctx;
    ctx.doc = &doc;
    for (const auto &cmd : CommandRegistry::commands()) {
        if (cmd.id == id && (!cmd.enabled || cmd.enabled(ctx))) {
            cmd.run(ctx);
            return true;
        }
    }
    return false;
}

Layer *solid(Document &doc, QColor colour)
{
    doc.scene().width = doc.scene().height = 32;
    Layer *l = doc.addLayer(LayerType::Drawing);
    doc.setCurrentLayer(l->uid);
    const QString name = doc.createDrawing(l->uid, 0);
    doc.exposeDrawing(l->uid, 0, 3, name);
    auto &b = l->drawingAt(0)->layer(ArtLayer::Line).bitmap;
    b.setImage(QImage(24, 24, QImage::Format_ARGB32_Premultiplied));
    b.edit().fill(colour);
    b.origin = { -12, -12 };
    return l;
}

QColor center(const Document &doc, int frame = 0)
{
    return Renderer::renderFrame(doc.scene(), frame, 1, true).pixelColor(16, 16);
}

QColor mix(BlendMode mode, QColor base, QColor over, double opacity = 1)
{
    QImage dest(1, 1, QImage::Format_ARGB32_Premultiplied);
    dest.fill(base);
    QImage src(1, 1, QImage::Format_ARGB32_Premultiplied);
    src.fill(over);
    QPainter p(&dest);
    p.setOpacity(opacity);
    compositeLayer(p, src, mode);
    p.end();
    return dest.pixelColor(0, 0);
}
}

class TestLayerArt : public QObject {
    Q_OBJECT
private slots:
    void blendMath()
    {
        using B = BlendMode;
        const QColor b(180, 120, 40), s(100, 150, 200);
        QCOMPARE(mix(B::LinearBurn, b, s), QColor(25, 15, 0));
        QCOMPARE(mix(B::Subtract, b, s), QColor(80, 0, 0));
        QCOMPARE(mix(B::Divide, b, s), QColor(255, 204, 51));
        QCOMPARE(mix(B::AddGlow, b, s), QColor(255, 255, 240));
        QCOMPARE(mix(B::GlowDodge, b, s), QColor(255, 255, 185));
        QCOMPARE(mix(B::VividLight, b, s), QColor(159, 146, 93));
        QCOMPARE(mix(B::LinearLight, b, s), QColor(125, 165, 185));
        QCOMPARE(mix(B::PinLight, b, s), QColor(180, 120, 145));
        QCOMPARE(mix(B::HardMix, b, s), QColor(255, 255, 0));
        QCOMPARE(mix(B::DarkerColor, b, s), b);
        QCOMPARE(mix(B::LighterColor, b, s), s);
        QCOMPARE(mix(B::Color, Qt::red, Qt::blue), QColor(54, 54, 255));
        QCOMPARE(mix(B::Hue, Qt::red, Qt::blue), QColor(54, 54, 255));
        QCOMPARE(mix(B::Saturation, Qt::red, QColor(128, 128, 128)), QColor(77, 77, 77));
        QCOMPARE(mix(B::Brightness, Qt::red, Qt::blue), QColor(94, 0, 0));
        QCOMPARE(mix(B::AddGlow, b, s, .5), QColor(230, 195, 140));
    }

    void modesRoundTripAndRespectAlpha()
    {
        QCOMPARE(blendModeNames().size(), 29);
        QCOMPARE(int(BlendMode::Add), 12);
        Layer l;
        for (int i = 0; i < int(BlendMode::PassThrough); ++i) {
            const BlendMode mode = BlendMode(i);
            l.blend = mode;
            QCOMPARE(io::layerFromJson(io::layerToJson(l))->blend, mode);
            if (mode != BlendMode::GlowDodge && mode != BlendMode::AddGlow)
                QCOMPARE(io::blendModeFromPsdKey(io::psdKeyFromBlendMode(mode)), mode);
            if (i <= int(BlendMode::Add))
                continue;
            const QColor base(64, 128, 191, 128);
            const QColor over(20, 40, 60, 128);
            // Compare the stored 8-bit channels. QColor itself can retain
            // fractional 16-bit components after unpremultiplication.
            QCOMPARE(mix(mode, Qt::transparent, over).rgba(), over.rgba());
            QCOMPARE(mix(mode, base, Qt::transparent).rgba(), base.rgba());
            QCOMPARE(mix(mode, base, over, 0).rgba(), base.rgba());
            QCOMPARE(mix(mode, base, over, .5).alpha(), 160);
        }
    }

    void deepExportKeepsBackdrop()
    {
        QImage dest(2, 1, QImage::Format_RGBA64_Premultiplied);
        const auto original = QRgba64::fromRgba64(12345, 50001, 15672, 65535);
        dest.fill(QColor::fromRgba64(original));
        QImage src(2, 1, QImage::Format_ARGB32_Premultiplied);
        src.fill(Qt::transparent);
        src.setPixelColor(0, 0, Qt::red);
        QPainter p(&dest);
        compositeLayer(p, src, BlendMode::Subtract);
        p.end();
        QCOMPARE(dest.pixelColor(0, 0).rgba64().red(), 0);
        QCOMPARE(dest.pixelColor(0, 0).rgba64().green(), 50001);
        QCOMPARE(dest.pixelColor(1, 0).rgba64().red(), 12345);
    }

    void groupsAndLegacyDocuments()
    {
        Document doc;
        solid(doc, QColor(200, 100, 80));
        Layer *child = solid(doc, QColor(50, 40, 30));
        child->blend = BlendMode::Subtract;
        auto group = std::make_unique<Layer>(LayerType::Group);
        auto &root = doc.scene().root;
        group->addChild(root->takeChild(child->indexInParent()));
        Layer *g = root->addChild(std::move(group), 0);
        QCOMPARE(center(doc), QColor(50, 40, 30));
        QJsonObject old = io::layerToJson(*g);
        QCOMPARE(io::layerFromJson(old)->blend, BlendMode::Normal);
        old.remove("explicitGroupBlend");
        QCOMPARE(io::layerFromJson(old)->blend, BlendMode::PassThrough);
        g->blend = BlendMode::PassThrough;
        QCOMPARE(center(doc), QColor(150, 60, 50));
        g->transform.channel(Channel::Opacity).setBaseValue(50);
        QCOMPARE(center(doc), QColor(175, 80, 65));
        g->mask.emplace();
        g->mask->fill(false);
        QCOMPARE(center(doc), QColor(200, 100, 80));
        QCOMPARE(io::layerFromJson(io::layerToJson(*g))->blend, BlendMode::PassThrough);
    }

    void photoshopFolders()
    {
        Document doc;
        Layer *child = solid(doc, Qt::blue);
        child->blend = BlendMode::LinearLight;
        auto &root = doc.scene().root;
        auto group = std::make_unique<Layer>(LayerType::Group);
        group->addChild(root->takeChild(child->indexInParent()));
        Layer *g = root->addChild(std::move(group), 0);
        for (BlendMode mode : { BlendMode::Normal, BlendMode::PassThrough }) {
            g->blend = mode;
            const auto layered = io::buildLayeredFrame(doc.scene(), 0, 8);
            io::psd::PsdDocument psd;
            QString error;
            QVERIFY2(io::psd::readPsd(io::psd::writePsd(layered, &error), &psd, &error),
                qPrintable(error));
            Document result;
            QVERIFY2(io::importPsdDocument(&result, psd, "Imported", { }, nullptr, &error),
                qPrintable(error));
            Layer *folder = result.scene().root->children.front().get();
            QVERIFY(folder->isContainer());
            QCOMPARE(folder->blend, mode);
            QCOMPARE(folder->children.size(), size_t(1));
            QCOMPARE(folder->children.front()->blend, BlendMode::LinearLight);
        }
    }

    void clipAndMonochrome()
    {
        Document doc;
        Layer *lower = solid(doc, QColor(200, 150, 100));
        Layer *upper = solid(doc, QColor(50, 30, 10));
        upper->clipToBelow = true;
        upper->blend = BlendMode::Subtract;
        QCOMPARE(center(doc), QColor(150, 120, 90));
        upper->visible = false;
        doc.setCurrentLayer(lower->uid);
        QVERIFY(command(doc, "layer.monochrome"));
        QCOMPARE(center(doc), QColor(Qt::white));
        QVERIFY(lower->clone(true)->monochrome);
        QVERIFY(io::layerFromJson(io::layerToJson(*lower))->monochrome);
        doc.undoStack()->undo();
        QCOMPARE(center(doc), QColor(200, 150, 100));
        doc.undoStack()->redo();
        QCOMPARE(center(doc), QColor(Qt::white));
        lower->drawingAt(0)->layer(ArtLayer::Line).bitmap.edit().fill(QColor(5, 5, 5, 100));
        QCOMPARE(center(doc).alpha(), 0);
    }

    void transferAndNavigate()
    {
        Document doc;
        Layer *lower = solid(doc, Qt::red);
        Layer *upper = solid(doc, Qt::blue);
        const auto timing = upper->exposure;
        const auto steps = doc.undoStack()->index();
        QVERIFY(command(doc, "layer.selectBelow"));
        QCOMPARE(doc.currentLayer(), lower);
        QVERIFY(command(doc, "layer.selectAbove"));
        QCOMPARE(doc.currentLayer(), upper);
        QVERIFY(command(doc, "layer.selectAbove"));
        QCOMPARE(doc.currentLayer(), upper);
        QVERIFY(!merge::transferDown(doc, upper->uid, [](int, int) { return false; }).isEmpty());
        QCOMPARE(doc.undoStack()->index(), steps);
        const QString error = merge::transferDown(doc, upper->uid);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(doc.currentLayer(), upper);
        QCOMPARE(upper->exposure, timing);
        QVERIFY(upper->drawingAt(0)->isEmpty());
        QCOMPARE(center(doc, 3), QColor(Qt::blue));
        QCOMPARE(doc.undoStack()->index(), steps + 1);
        doc.undoStack()->undo();
        QVERIFY(!upper->drawingAt(0)->isEmpty());
        QCOMPARE(lower->drawingAt(0)->layer(ArtLayer::Line).bitmap.image().pixelColor(12, 12),
            QColor(Qt::red));
    }

    void rasterizeAndRecolour()
    {
        Document doc;
        auto *l = solid(doc, QColor(255, 0, 0, 130));
        auto &palette = doc.scene().palettes.palettes[0];
        const auto green = palette.addSolid("Green", Qt::green);
        const auto blue = palette.addSolid("Blue", Qt::blue);
        l->artMode.fill(ArtMode::Vector);
        auto &d = *l->drawingAt(0);
        QPainterPath path;
        path.addRect(-5, -5, 10, 10);
        d.layer(ArtLayer::Line).fills.push_back({ newUid(), path, green });
        Drawing hidden = d;
        hidden.name = "Unused";
        l->drawings[hidden.name] = hidden;
        const auto timing = l->exposure;
        const auto steps = doc.undoStack()->index();
        QVERIFY(command(doc, "layer.rasterize"));
        QCOMPARE(doc.undoStack()->index(), steps + 1);
        QCOMPARE(l->exposure, timing);
        QCOMPARE(center(doc), QColor(Qt::green));
        QVERIFY(l->findDrawing("Unused")->layer(ArtLayer::Line).fills.isEmpty());
        QCOMPARE(l->artMode[int(ArtLayer::Line)], ArtMode::Bitmap);
        doc.setCurrentColor(blue);
        QVERIFY(command(doc, "layer.convertToDrawingColor"));
        QCOMPARE(center(doc), QColor(Qt::blue));
        QCOMPARE(Renderer::renderFrame(doc.scene(), 0, 1, true).pixelColor(6, 6),
            QColor(0, 0, 255, 130));
        doc.undoStack()->undo();
        QCOMPARE(center(doc), QColor(Qt::green));
        doc.undoStack()->undo();
        QCOMPARE(l->drawingAt(0)->layer(ArtLayer::Line).fills.size(), 1);
        QCOMPARE(l->artMode[int(ArtLayer::Line)], ArtMode::Vector);
        l->locked = true;
        QVERIFY(!command(doc, "layer.rasterize"));
    }

    void oversizedConversionIsAtomic()
    {
        Document doc;
        Layer *l = solid(doc, Qt::red);
        l->artMode.fill(ArtMode::Vector);
        QPainterPath path;
        path.addRect(-2, -2, 4, 4);
        auto &d = *l->drawingAt(0);
        d.layer(ArtLayer::Line).fills.push_back({ newUid(), path, doc.currentColor() });
        Drawing big = d;
        big.name = "Oversized";
        big.layer(ArtLayer::Line).fills.first().path.addRect(-50000, 0, 100000, 4);
        l->drawings[big.name] = big;
        const int steps = doc.undoStack()->index();
        QVERIFY(command(doc, "layer.rasterize"));
        QCOMPARE(doc.undoStack()->index(), steps);
        QCOMPARE(d.layer(ArtLayer::Line).fills.size(), 1);
        QCOMPARE(l->artMode[int(ArtLayer::Line)], ArtMode::Vector);
    }

    void eraseVisibleLayersFromEmptyCell()
    {
        Document doc;
        auto *a = solid(doc, Qt::blue);
        auto *b = solid(doc, Qt::red);
        auto *hidden = solid(doc, Qt::green);
        hidden->visible = false;
        auto *locked = solid(doc, Qt::black);
        locked->locked = true;
        auto *empty = doc.addLayer(LayerType::Drawing);
        doc.setCurrentLayer(empty->uid);
        doc.setCurrentArtLayer(ArtLayer::Line);
        EraserTool tool;
        tool.setContext(&doc, nullptr, nullptr);
        tool.settings().applyTo = int(fillops::ApplyTo::VisibleLayers);
        tool.settings().hardness = 1;
        const int steps = doc.undoStack()->index();
        auto alpha = [](Layer *l) {
            const auto &bm = l->drawingAt(0)->layer(ArtLayer::Line).bitmap;
            const auto p = bm.toPixel({ 0, 0 }).toPoint();
            return bm.image().pixelColor(p).alpha();
        };
        ToolEvent e;
        tool.press(e);
        tool.release(e);
        QCOMPARE(alpha(a), 0);
        QCOMPARE(alpha(b), 0);
        QCOMPARE(alpha(hidden), 255);
        QCOMPARE(alpha(locked), 255);
        QVERIFY(empty->drawings.empty());
        QCOMPARE(doc.undoStack()->index(), steps + 1);
        doc.undoStack()->undo();
        QCOMPARE(alpha(a), 255);
        QCOMPARE(alpha(b), 255);
        b->lockAlpha = true;
        QVERIFY(tool.eraseLasso({ { -4, -4 }, { -4, 4 }, { 4, 4 }, { 4, -4 } }));
        QCOMPARE(alpha(a), 0);
        QCOMPARE(alpha(b), 255);
    }
};

QTEST_MAIN(TestLayerArt)
#include "tst_layer_art.moc"
