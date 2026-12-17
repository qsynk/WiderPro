#include "core/Document.h"
#include "panels/PanelRegistry.h"
#include "panels/profiler/RenderProfiler.h"
#include "panels/profiler/RenderProfilerPanel.h"

#include <QTreeWidget>
#include <QtTest>

#include <cmath>

using namespace wp;

class TstRenderProfiler : public QObject {
    Q_OBJECT

private slots:
    void profilesLayersAndEffectsAndFlagsSerialPath()
    {
        Document doc;
        doc.resetScene(Scene::createDefault());
        doc.setSceneSettings(320, 240, 24.0, 12, Qt::white);

        // Layer 1: plain bitmap drawing (parallel-safe).
        Layer *base = doc.scene().drawingLayers().first();
        base->name = QStringLiteral("Ink");
        Drawing d1;
        d1.name = QStringLiteral("1");
        d1.layer(ArtLayer::Line).bitmap.origin = QPointF(-80, -60);
        d1.layer(ArtLayer::Line).bitmap.image
            = QImage(160, 120, QImage::Format_ARGB32_Premultiplied);
        d1.layer(ArtLayer::Line).bitmap.image.fill(QColor(20, 20, 20, 255));
        base->drawings[QStringLiteral("1")] = d1;
        base->exposure[0] = QStringLiteral("1");

        // Layer 2: drawing with Blur + Glow effects (forces serial path).
        Layer *fxLayer = doc.addLayer(LayerType::Drawing, QStringLiteral("GlowFX"));
        Drawing d2;
        d2.name = QStringLiteral("1");
        d2.layer(ArtLayer::Line).bitmap.origin = QPointF(-80, -60);
        d2.layer(ArtLayer::Line).bitmap.image
            = QImage(160, 120, QImage::Format_ARGB32_Premultiplied);
        d2.layer(ArtLayer::Line).bitmap.image.fill(QColor(255, 220, 80, 255));
        fxLayer->drawings[QStringLiteral("1")] = d2;
        fxLayer->exposure[0] = QStringLiteral("1");

        LayerEffect blur = LayerEffect::create(LayerEffect::Type::Blur);
        blur.params.insert(QStringLiteral("radius"), 12.0);
        LayerEffect glow = LayerEffect::create(LayerEffect::Type::Glow);
        glow.params.insert(QStringLiteral("radius"), 10.0);
        LayerEffect disabled = LayerEffect::create(LayerEffect::Type::Posterize);
        disabled.enabled = false;
        fxLayer->effects = { blur, glow, disabled };

        // Layer 3: hidden layer must be skipped by profiler.
        Layer *hidden = doc.addLayer(LayerType::Drawing, QStringLiteral("Hidden"));
        hidden->visible = false;

        const FrameProfile prof = profileFrame(doc.scene(), 0, 1.0);
        QCOMPARE(prof.width, 320);
        QCOMPARE(prof.height, 240);
        QCOMPARE(prof.canRenderInBands, false);
        QVERIFY(prof.fullFrameMs >= 0.0);
        QCOMPARE(prof.layers.size(), 2); // Ink and GlowFX (Hidden skipped)

        // Sorted descending by totalMs.
        QVERIFY(prof.layers[0].totalMs >= prof.layers[1].totalMs);

        // Sum of share percentages is ~100%.
        double sumShare = 0.0;
        const LayerProfile *fxProf = nullptr;
        const LayerProfile *inkProf = nullptr;
        for (const LayerProfile &lp : prof.layers) {
            sumShare += lp.sharePercent;
            if (lp.layerUid == fxLayer->uid)
                fxProf = &lp;
            if (lp.layerUid == base->uid)
                inkProf = &lp;
        }
        QVERIFY(std::abs(sumShare - 100.0) < 0.1 || prof.sumLayerMs <= 1e-6);
        QVERIFY(fxProf != nullptr);
        QVERIFY(inkProf != nullptr);
        QCOMPARE(fxProf->blocksParallelBands, true);
        QCOMPARE(inkProf->blocksParallelBands, false);
        QCOMPARE(fxProf->effects.size(), 2); // Disabled Posterize excluded
        QCOMPARE(fxProf->bitmapPixels, qint64(160 * 120));

        const QString report = formatProfileReport(prof);
        QVERIFY(report.contains(QStringLiteral("GlowFX")));
        QVERIFY(report.contains(QStringLiteral("Ink")));

        // Verify panel populates top-level and effect child items cleanly.
        AppContext ctx;
        ctx.doc = &doc;
        RenderProfilerPanel panel(ctx);
        panel.runProfile();
        QCOMPARE(panel.treeWidget()->topLevelItemCount(), 2);
    }

    void panelRegistered()
    {
        bool found = false;
        for (const PanelInfo &p : PanelRegistry::panels()) {
            if (p.id == QLatin1String("renderprofiler")) {
                found = true;
                QCOMPARE(p.area, Qt::BottomDockWidgetArea);
                QCOMPARE(p.tabGroup, QStringLiteral("bottom"));
                QVERIFY(bool(p.create));
            }
        }
        QVERIFY(found);
    }
};

QTEST_MAIN(TstRenderProfiler)
#include "tst_render_profiler.moc"
