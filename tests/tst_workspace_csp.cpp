// Wrap-around canvas (G159), shortcut presets (G160), xsheet ripple / fill
// handle, overwrite preference and hold-to-flip (G187), episode manager (G185).

#include "app/ActionManager.h"
#include "app/CommandRegistry.h"
#include "app/MainWindow.h"
#include "app/Preferences.h"
#include "app/ShortcutPresets.h"
#include "app/dialogs/EpisodeManagerDialog.h"
#include "app/prefs/PreferencesDialog.h"
#include "canvas/CanvasView.h"
#include "core/Document.h"
#include "core/WrapTile.h"
#include "io/ProjectIO.h"
#include "io/episode/Episode.h"
#include "panels/xsheet/XsheetPanel.h"
#include "render/Renderer.h"
#include "tools/BrushTool.h"
#include "tools/ToolRegistry.h"
#include "tools/drawing/EraserTool.h"
#include "tools/inkpaint/FillOps.h"
#include "app/shell/CanvasInteraction.h"
#include "TestSupport.h"

#include <QComboBox>
#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QFile>
#include <QPainter>
#include <QSet>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>

using namespace wp;

namespace {

constexpr int kTile = 200; // Scene size of the wrap tests (tile = camera)

ToolEvent ev(double x, double y, qint64 t = 0)
{
    ToolEvent e;
    e.stagePos = QPointF(x, y);
    e.viewPos = e.stagePos;
    e.pressure = 1.0f;
    e.rawPressure = 1.0f;
    e.timestampMs = t;
    return e;
}

void dab(Tool &tool, QPointF p)
{
    tool.press(ev(p.x(), p.y(), 0));
    tool.move(ev(p.x() + 0.5, p.y(), 8));
    tool.release(ev(p.x() + 0.5, p.y(), 16));
}

int alphaAt(const BitmapCanvas &bm, QPointF local)
{
    const QPointF px = bm.toPixel(local);
    const int x = int(std::floor(px.x())), y = int(std::floor(px.y()));
    if (bm.image.isNull() || x < 0 || y < 0 || x >= bm.image.width() || y >= bm.image.height())
        return 0;
    return qAlpha(bm.image.convertToFormat(QImage::Format_ARGB32_Premultiplied).pixel(x, y));
}

QString writeCut(const QString &dir, const QString &name, int frames, double fps, int w, int h,
    const QColor &bg)
{
    Scene scene;
    scene.name = name;
    scene.width = w;
    scene.height = h;
    scene.fps = fps;
    scene.backgroundColor = bg;
    scene.setFrameCount(frames);
    const QString path = QDir(dir).filePath(name + QStringLiteral(".wpro"));
    QString err;
    if (!io::saveScene(scene, path, &err))
        qWarning("writeCut: %s", qPrintable(err));
    return path;
}

} // namespace

class TestWorkspaceCsp : public QObject {
    Q_OBJECT

    Document *m_doc = nullptr;
    Drawing *drawing() { return m_doc->currentLayer()->drawingAt(m_doc->currentFrame()); }
    BitmapCanvas &bitmap() { return drawing()->layer(ArtLayer::Line).bitmap; }

    void makeWrapDoc(bool wrap)
    {
        delete m_doc;
        m_doc = new Document;
        m_doc->resetScene(Scene::createDefault());
        m_doc->setSceneSettings(kTile, kTile, 24.0, 12, Qt::white);
        Layer *layer = m_doc->currentLayer();
        const QString name = m_doc->createDrawing(layer->uid, 0);
        m_doc->exposeDrawing(layer->uid, 0, 5, name);
        m_doc->setCurrentFrame(0);
        layer->artMode[size_t(int(ArtLayer::Line))] = ArtMode::Bitmap;
        m_doc->setCurrentArtLayer(ArtLayer::Line);
        if (wrap)
            m_doc->modifyLayer(layer->uid, QStringLiteral("wrap"), [](Layer &l) { l.wrapAround = true; });
        m_doc->undoStack()->clear();
    }
    template <class T> T *tool()
    {
        auto *t = new T;
        t->setContext(m_doc, nullptr, nullptr);
        t->setParent(m_doc);
        return t;
    }

private slots:
    void initTestCase() { QStandardPaths::setTestModeEnabled(true); }
    void cleanupTestCase() { delete m_doc; }

    // ---- G159: wrap-around canvas ---------------------------------------------------
    void tileHelpersFoldExactly()
    {
        BitmapCanvas bc;
        bc.scale = 1.0;
        const QRectF tile(-50, -40, 100, 80);
        QVERIFY(wrap::padForWrap(bc, tile, 10));
        QCOMPARE(bc.image.size(), QSize(120, 100));
        QCOMPARE(bc.origin, QPointF(-60, -50));
        BitmapCanvas before = bc;
        // A pixel written in the right padding (x = 55, y = 0) belongs at x = -45.
        QImage img = bc.image;
        img.setPixel(QPoint(115, 50), qRgba(255, 0, 0, 255)); // local (55, 0)
        bc.image = img;
        wrap::foldToTile(bc, before, tile);
        QCOMPARE(bc.image.size(), QSize(100, 80));
        QCOMPARE(bc.origin, tile.topLeft());
        QCOMPARE(alphaAt(bc, QPointF(-45, 0)), 255);
        int painted = 0;
        for (int y = 0; y < bc.image.height(); ++y)
            for (int x = 0; x < bc.image.width(); ++x)
                painted += qAlpha(bc.image.pixel(x, y)) > 0;
        QCOMPARE(painted, 1);
    }

    // Paints the same stroke on a wrapping and on a plain layer and returns both bitmaps' alpha
    // at the given local points.
    void strokeAlphas(const QVector<QPointF> &stroke, const QVector<QPointF> &wrapped,
        const QVector<QPointF> &reference, QVector<int> *wrapAlpha, QVector<int> *plainAlpha)
    {
        auto paint = [&](bool wrap) {
            makeWrapDoc(wrap);
            auto *brush = tool<BrushTool>();
            brush->setBrushSize(30);
            qint64 t = 0;
            brush->press(ev(stroke.first().x(), stroke.first().y(), t));
            for (int i = 1; i < stroke.size(); ++i)
                brush->move(ev(stroke[i].x(), stroke[i].y(), t += 8));
            brush->release(ev(stroke.last().x(), stroke.last().y(), t += 8));
        };
        paint(true);
        for (const QPointF &p : wrapped)
            wrapAlpha->push_back(alphaAt(bitmap(), p));
        QCOMPARE(bitmap().image.size(), QSize(kTile, kTile)); // Folded back to exactly one tile
        QCOMPARE(m_doc->undoStack()->count(), 1);
        paint(false);
        for (const QPointF &p : reference)
            plainAlpha->push_back(alphaAt(bitmap(), p));
    }

    void dabAcrossRightEdgeAppearsAtLeft()
    {
        const double e = kTile / 2.0; // Right edge in stage / local coordinates
        QVector<QPointF> stroke;
        for (int i = 0; i <= 20; ++i)
            stroke.push_back(QPointF(e - 30 + i * 2.0, 0)); // Ends 10 px past the edge
        QVector<QPointF> wrapped, reference;
        for (double d : { 1.0, 3.0, 5.0, 8.0 }) {
            wrapped.push_back(QPointF(-e + d, 0)); // Left edge...
            reference.push_back(QPointF(e + d, 0)); // ...is where the plain stroke went past the right edge
        }
        QVector<int> w, r;
        strokeAlphas(stroke, wrapped, reference, &w, &r);
        QCOMPARE(w.size(), 4);
        QVERIFY(r[0] > 10); // The plain stroke really crosses the edge
        QVERIFY(w[0] > 10);
        for (int i = 0; i < 4; ++i)
            QCOMPARE(w[i], r[i]); // Same pixels, moved by one tile width
        QCOMPARE(alphaAt(bitmap(), QPointF(0, 0)), 0);
    }

    void dabAcrossBottomEdgeAndCornerWrapsBothWays()
    {
        const double e = kTile / 2.0;
        QVector<QPointF> stroke;
        for (int i = 0; i <= 20; ++i)
            stroke.push_back(QPointF(e - 30 + i * 2.0, e - 30 + i * 2.0)); // Diagonal through the corner
        QVector<QPointF> wrapped = { { -e + 5, -e + 5 }, { -e + 5, e - 15 }, { e - 15, -e + 5 } };
        QVector<QPointF> reference = { { e + 5, e + 5 }, { e + 5, e - 15 }, { e - 15, e + 5 } };
        QVector<int> w, r;
        strokeAlphas(stroke, wrapped, reference, &w, &r);
        QVERIFY(r[0] > 10);
        for (int i = 0; i < 3; ++i)
            QCOMPARE(w[i], r[i]);
        // At least the opposite corner really got paint.
        QVERIFY(w[0] > 10);
    }

    void withoutWrapNothingAppearsAtTheOtherEdge()
    {
        makeWrapDoc(false);
        auto *brush = tool<BrushTool>();
        brush->setBrushSize(30);
        const double edge = kTile / 2.0;
        dab(*brush, QPointF(edge - 4, 0));
        QCOMPARE(alphaAt(bitmap(), QPointF(-edge + 3, 0)), 0);
        QVERIFY(alphaAt(bitmap(), QPointF(edge - 5, 0)) > 10);
    }

    void nonPaintingToolsEditThePlainTileNotAPaddedCopy()
    {
        makeWrapDoc(true);
        const double e = kTile / 2.0;
        BitmapCanvas &bm = bitmap();
        bm.scale = 1.0;
        bm.origin = QPointF(-e, -e);
        bm.image = QImage(kTile, kTile, QImage::Format_ARGB32_Premultiplied);
        bm.image.fill(QColor(0, 0, 255));
        // Default (select, text, close gap...): the bitmap is not padded, commit does not fold.
        DrawingEdit plain(m_doc);
        QString err;
        QVERIFY(plain.begin(&err, false));
        QCOMPARE(bitmap().image.size(), QSize(kTile, kTile));
        plain.cancel();
        QCOMPARE(bitmap().image.size(), QSize(kTile, kTile));
        // Painting tools opt in: padded while editing, folded back exactly on commit and cancel.
        DrawingEdit paint(m_doc);
        paint.setWrapPadding(true);
        QVERIFY(paint.begin(&err, false));
        QVERIFY(bitmap().image.width() > kTile);
        paint.cancel();
        QCOMPARE(bitmap().image.size(), QSize(kTile, kTile));
        QVERIFY(paint.begin(&err, false));
        paint.abandon();
        paint.setWrapPadding(false);
        QCOMPARE(m_doc->undoStack()->count(), 0);
    }

    void zoomedFarOutTilesTheWholeViewport()
    {
        makeWrapDoc(true);
        const double e = kTile / 2.0;
        BitmapCanvas &bm = bitmap();
        bm.scale = 1.0;
        bm.origin = QPointF(-e, -e);
        bm.image = QImage(kTile, kTile, QImage::Format_ARGB32_Premultiplied);
        bm.image.fill(QColor(0, 0, 255));
        QImage out(400, 400, QImage::Format_ARGB32_Premultiplied);
        out.fill(Qt::transparent);
        {
            QPainter p(&out);
            p.translate(10, 10);
            p.scale(0.05, 0.05); // 8000 units across: 40 tiles per axis
            DrawingStyle st;
            st.wrapTile = wrap::tileRect(*m_doc->currentLayer(), m_doc->scene());
            Renderer::drawCel(p, *m_doc->currentLayer(), *drawing(), m_doc->scene().palettes, st,
                false, false, std::nullopt);
        }
        QCOMPARE(out.pixelColor(395, 395).alpha(), 255);
        QCOMPARE(out.pixelColor(200, 395).alpha(), 255);
    }

    void eraserWrapsAcrossTheEdge()
    {
        makeWrapDoc(true);
        const double e = kTile / 2.0;
        // Fill the whole tile with solid colour.
        BitmapCanvas &bm = bitmap();
        bm.scale = 1.0;
        bm.origin = QPointF(-e, -e);
        bm.image = QImage(kTile, kTile, QImage::Format_ARGB32_Premultiplied);
        bm.image.fill(QColor(0, 0, 255));
        auto *eraser = tool<EraserTool>();
        dab(*eraser, QPointF(e - 4, 0));
        const BitmapCanvas &after = bitmap();
        QCOMPARE(after.image.size(), QSize(kTile, kTile));
        QCOMPARE(alphaAt(after, QPointF(e - 6, 0)), 0); // Erased at the dab
        QCOMPARE(alphaAt(after, QPointF(-e + 3, 0)), 0); // And on the other side
        QCOMPARE(alphaAt(after, QPointF(-e + 60, 0)), 255); // Elsewhere untouched
    }

    void fillResultsFoldIntoTheTile()
    {
        makeWrapDoc(true);
        const double e = kTile / 2.0;
        const QVector<fillops::TargetInfo> targets
            = fillops::rangeTargets(*m_doc, fillops::ApplyTo::Current, true);
        QCOMPARE(targets.size(), 1);
        QVERIFY(!targets[0].wrapTile.isNull());
        QCOMPARE(targets[0].wrapTile, QRectF(-e, -e, kTile, kTile));
        // An op that paints a block crossing the right edge (as a fill growing the bitmap would).
        auto op = [](Drawing &d, const fillops::TargetInfo &t, const fillops::FillContext &) {
            BitmapCanvas &bc = fillops::targetArt(d, t).bitmap;
            bc.scale = 1.0;
            bc.ensureCovers(QRectF(80, -10, 40, 20));
            QPainter p(&bc.image);
            p.setCompositionMode(QPainter::CompositionMode_Source);
            p.fillRect(QRectF(bc.toPixel(QPointF(90, -10)), bc.toPixel(QPointF(110, 10))),
                QColor(255, 0, 0));
            p.end();
            paintops::Result r;
            r.created = 1;
            return r;
        };
        QString why;
        QVERIFY2(fillops::runFillSync(*m_doc, targets, selops::Refer::Editing, QStringLiteral("Fill"),
                     op, nullptr, &why),
            qPrintable(why));
        const BitmapCanvas &bm = bitmap();
        QCOMPARE(bm.image.size(), QSize(kTile, kTile));
        QCOMPARE(alphaAt(bm, QPointF(95, 0)), 255); // Inside the tile
        QCOMPARE(alphaAt(bm, QPointF(-e + 5, 0)), 255); // Wrapped part (x 100..110 -> -100..-90)
        QCOMPARE(alphaAt(bm, QPointF(-e + 15, 0)), 0);
    }

    void canvasShowsTilesButOutputDoesNot()
    {
        makeWrapDoc(true);
        const double e = kTile / 2.0;
        BitmapCanvas &bm = bitmap();
        bm.scale = 1.0;
        bm.origin = QPointF(-e, -e);
        bm.image = QImage(kTile, kTile, QImage::Format_ARGB32_Premultiplied);
        bm.image.fill(Qt::transparent);
        {
            QPainter p(&bm.image);
            p.fillRect(QRect(150, 90, 20, 20), QColor(255, 0, 0)); // local x -50..-30? no: 150-100=50..70
        }
        // Local x 50..70, y -10..10 is red; the tile spans -100..100.
        QImage img(3 * kTile, kTile, QImage::Format_ARGB32_Premultiplied);
        auto paint = [&](bool output) {
            img.fill(Qt::transparent);
            QPainter p(&img);
            p.translate(1.5 * kTile, 0.5 * kTile); // Stage origin in the middle of the picture
            Renderer::Options opt;
            opt.drawBackground = false;
            opt.output = output;
            Renderer::drawLayer(p, m_doc->scene(), *m_doc->scene().root, 0, opt);
            p.end();
        };
        auto redAt = [&](double sx) { return qRed(img.pixel(int(1.5 * kTile + sx), int(0.5 * kTile))) > 200 && qAlpha(img.pixel(int(1.5 * kTile + sx), int(0.5 * kTile))) > 200; };
        paint(false);
        QVERIFY(redAt(60)); // The tile itself
        QVERIFY(redAt(60 - kTile)); // Copy to the left
        QVERIFY(redAt(60 + kTile)); // Copy to the right
        QVERIFY(!redAt(10));
        paint(true);
        QVERIFY(redAt(60));
        QVERIFY(!redAt(60 - kTile));
        QVERIFY(!redAt(60 + kTile));
        // renderFrame (what export uses) never tiles: same image with and without the flag.
        const QImage with = Renderer::renderFrame(m_doc->scene(), 0, 1.0, false);
        m_doc->modifyLayer(m_doc->currentLayerUid(), QStringLiteral("off"), [](Layer &l) { l.wrapAround = false; });
        const QImage without = Renderer::renderFrame(m_doc->scene(), 0, 1.0, false);
        QCOMPARE(with, without);
    }

    void wrapKeepsCanvasCachesExact()
    {
        makeWrapDoc(false);
        const double e = kTile / 2.0;
        BitmapCanvas &bm = bitmap();
        bm.scale = 1.0;
        bm.origin = QPointF(-e, -e);
        bm.image = QImage(kTile, kTile, QImage::Format_ARGB32_Premultiplied);
        bm.image.fill(Qt::transparent);
        QPainter(&bm.image).fillRect(QRect(150, 90, 20, 20), QColor(0, 160, 0));
        CanvasView::setCacheVerification(true);
        auto off = qScopeGuard([] { CanvasView::setCacheVerification(false); });
        const int before = CanvasView::cacheMismatches();
        Layer *other = m_doc->addLayer(LayerType::Drawing);
        Q_UNUSED(other);
        m_doc->setCurrentLayer(m_doc->scene().drawingLayers().first()->uid);
        CanvasView canvas(m_doc);
        canvas.resize(600, 300);
        (void)canvas.grab();
        (void)canvas.grab();
        m_doc->modifyLayer(m_doc->currentLayerUid(), QStringLiteral("wrap"),
            [](Layer &l) { l.wrapAround = true; });
        (void)canvas.grab();
        (void)canvas.grab();
        m_doc->setCurrentLayer(m_doc->scene().drawingLayers().last()->uid);
        (void)canvas.grab();
        m_doc->setCurrentLayer(m_doc->scene().drawingLayers().first()->uid);
        m_doc->modifyLayer(m_doc->currentLayerUid(), QStringLiteral("wrap"),
            [](Layer &l) { l.wrapAround = false; });
        (void)canvas.grab();
        QCOMPARE(CanvasView::cacheMismatches(), before);
    }

    void wrapSettingsSurviveSaveAndOldFilesOpenUnchanged()
    {
        makeWrapDoc(true);
        m_doc->modifyLayer(m_doc->currentLayerUid(), QStringLiteral("tile"), [](Layer &l) {
            l.wrapTileWidth = 128;
            l.wrapTileHeight = 64;
        });
        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("w.wpro"));
        QVERIFY(io::saveScene(m_doc->scene(), path));
        std::unique_ptr<Scene> back = io::loadScene(path);
        QVERIFY(back);
        const Layer *l = back->drawingLayers().first();
        QVERIFY(l->wrapAround);
        QCOMPARE(l->wrapTileWidth, 128);
        QCOMPARE(l->wrapTileHeight, 64);
        QCOMPARE(wrap::tileRect(*l, *back), QRectF(-64, -32, 128, 64));
        // A layer without the keys loads as a normal layer.
        m_doc->modifyLayer(m_doc->currentLayerUid(), QStringLiteral("off"), [](Layer &x) {
            x.wrapAround = false;
            x.wrapTileWidth = x.wrapTileHeight = 0;
        });
        const QJsonObject obj = io::layerToJson(*m_doc->currentLayer());
        QVERIFY(!obj.contains(QStringLiteral("wrapAround")));
        QVERIFY(!io::layerFromJson(obj)->wrapAround);
    }

    void wrapCommandTogglesTheLayerUndoably()
    {
        makeWrapDoc(false);
        const AppContext ctx = [this] {
            AppContext c;
            c.doc = m_doc;
            return c;
        }();
        bool found = false;
        for (const CommandInfo &c : CommandRegistry::commands())
            if (c.id == QLatin1String("layer.wrapAround")) {
                found = true;
                QVERIFY(c.run);
                c.run(ctx);
                QVERIFY(m_doc->currentLayer()->wrapAround);
                QVERIFY(c.checked(ctx));
                QCOMPARE(m_doc->undoStack()->count(), 1);
                m_doc->undoStack()->undo();
                QVERIFY(!m_doc->currentLayer()->wrapAround);
            }
        QVERIFY(found);
    }

    // ---- G160: shortcut presets ---------------------------------------------------------
    void presetsListAndIdsExistWithoutDuplicateKeys()
    {
        QStringList ids;
        for (const ShortcutPresetInfo &p : ShortcutPresets::all())
            ids << p.id;
        QCOMPARE(ids,
            (QStringList { "widerpro", "csp", "sai", "harmony", "tvpaint", "photoshop" }));
        QSet<QString> known;
        for (const CommandInfo &c : CommandRegistry::commands())
            known.insert(c.id);
        for (const auto &f : ToolRegistry::factories()) {
            std::unique_ptr<Tool> t(f());
            known.insert(QStringLiteral("tool.") + t->id());
        }
        for (const QString &id : ids) {
            bool ok = false;
            const QMap<QString, QString> map = ShortcutPresets::load(id, &ok);
            QVERIFY2(ok, qPrintable(id));
            if (id != QLatin1String("widerpro"))
                QVERIFY2(map.size() >= 12, qPrintable(id));
            QSet<QString> keys;
            for (auto it = map.begin(); it != map.end(); ++it) {
                QVERIFY2(known.contains(it.key()), qPrintable(id + ": unknown id " + it.key()));
                const QKeySequence seq(it.value(), QKeySequence::PortableText);
                QVERIFY2(!seq.isEmpty(), qPrintable(id + ": bad key for " + it.key()));
                const QString norm = seq.toString(QKeySequence::PortableText);
                QVERIFY2(!keys.contains(norm), qPrintable(id + ": duplicate key " + norm));
                keys.insert(norm);
            }
        }
        QVERIFY(ShortcutPresets::load(QStringLiteral("nope")).isEmpty());
        bool ok = true;
        ShortcutPresets::load(QStringLiteral("nope"), &ok);
        QVERIFY(!ok);
    }

    void applyingAPresetWinsConflictsAndStaysCustomisable()
    {
        ActionManager *am = ActionManager::instance();
        // Register an action for every command and tool, as the main window does.
        for (const CommandInfo &c : CommandRegistry::commands())
            am->add(c.id, QString::fromLatin1(c.text), c.shortcut.resolve(), QStringLiteral("Test"));
        for (const auto &f : ToolRegistry::factories()) {
            std::unique_ptr<Tool> t(f());
            am->add(QStringLiteral("tool.") + t->id(), t->name(), t->defaultShortcut(),
                QStringLiteral("Test"));
        }
        am->resetAll();
        auto keyOf = [am](const QString &id) { return am->action(id)->shortcut(); };
        auto holderOf = [am](const QKeySequence &k, const QString &except) {
            return am->conflict(k, except);
        };

        for (const ShortcutPresetInfo &info : ShortcutPresets::all()) {
            am->resetAll();
            const QMap<QString, QString> map = ShortcutPresets::load(info.id);
            // Who holds a preset key by default (outside the preset)?
            QSet<QString> expectedLosers;
            for (auto it = map.begin(); it != map.end(); ++it) {
                const QKeySequence k(it.value(), QKeySequence::PortableText);
                const QString holder = holderOf(k, it.key());
                if (!holder.isEmpty() && !map.contains(holder))
                    expectedLosers.insert(holder);
            }
            const ShortcutPresetReport rep = ShortcutPresets::apply(info.id, am);
            QVERIFY(rep.ok);
            QVERIFY(rep.missing.isEmpty());
            QCOMPARE(rep.applied, int(map.size()));
            for (auto it = map.begin(); it != map.end(); ++it)
                QCOMPARE(keyOf(it.key()), QKeySequence(it.value(), QKeySequence::PortableText));
            QSet<QString> reported;
            for (const QString &c : rep.conflicts) {
                const QStringList parts = c.split(QLatin1Char('|'));
                QCOMPARE(parts.size(), 3);
                reported.insert(parts[0]);
                QVERIFY(keyOf(parts[0]).isEmpty()); // The loser is left without it
                QVERIFY(map.contains(parts[2])); // The winner is a preset command
            }
            QCOMPARE(reported, expectedLosers);
            // No key is used twice afterwards.
            QSet<QString> seen;
            for (const ActionManager::Info &i : am->all()) {
                const QKeySequence k = i.action->shortcut();
                if (k.isEmpty())
                    continue;
                const QString s = k.toString(QKeySequence::PortableText);
                QVERIFY2(!seen.contains(s), qPrintable(info.id + " duplicate " + s));
                seen.insert(s);
            }
            QCOMPARE(ShortcutPresets::current(), info.id);
        }
        // Photoshop takes Ctrl+Shift+I from its default owner, and the owner is reported.
        am->resetAll();
        const QString owner = holderOf(QKeySequence(QStringLiteral("Ctrl+Shift+I")), QString());
        QVERIFY(!owner.isEmpty());
        const ShortcutPresetReport ps = ShortcutPresets::apply(QStringLiteral("photoshop"), am);
        QVERIFY(ps.conflicts.join(QLatin1Char(',')).contains(owner));
        // Still customisable afterwards.
        QVERIFY(PreferencesDialog::assignShortcut(
            QStringLiteral("tool.brush"), QKeySequence(QStringLiteral("Ctrl+Alt+Shift+F12")), false));
        QCOMPARE(keyOf(QStringLiteral("tool.brush")), QKeySequence(QStringLiteral("Ctrl+Alt+Shift+F12")));
        // The WiderPro preset restores the defaults.
        const ShortcutPresetReport back = ShortcutPresets::apply(QStringLiteral("widerpro"), am);
        QVERIFY(back.ok);
        QCOMPARE(back.applied, 0);
        QCOMPARE(keyOf(owner), am->all().isEmpty() ? QKeySequence() : keyOf(owner));
        QVERIFY(!keyOf(owner).isEmpty());
        am->resetAll();
    }

    void preferencesPageOffersThePresets()
    {
        PreferencesDialog dlg;
        dlg.showPage(PreferencesDialog::Shortcuts);
        auto *combo = dlg.findChild<QComboBox *>(QStringLiteral("shortcutPresetCombo"));
        QVERIFY(combo);
        QCOMPARE(combo->count(), 7); // Custom + 6 presets
        QCOMPARE(combo->itemData(1).toString(), QStringLiteral("widerpro"));
        QCOMPARE(combo->itemText(2), QStringLiteral("Clip Studio Paint"));
    }

    // ---- G187: xsheet fill handle and ripple, overwrite pref, hold flip ------------------
    void xsheetFillHandleRepeatsThePattern()
    {
        Document doc;
        wptest::useVectorArt(doc);
        Layer *l = doc.currentLayer();
        for (const QString n : { "1", "2" }) {
            Drawing d;
            d.name = n;
            doc.setDrawing(l->uid, d, QStringLiteral("d"));
        }
        QVector<QString> exp(doc.scene().frameCount);
        exp[0] = "1";
        exp[1] = "2";
        doc.setExposure(l->uid, exp, QStringLiteral("exp"));
        doc.undoStack()->clear();
        AppContext ctx;
        ctx.doc = &doc;
        XsheetPanel panel(ctx);
        panel.resize(400, 600);
        panel.show();
        CellSelection sel;
        sel.layers = { l->uid };
        sel.from = 0;
        sel.to = 1;
        doc.setCellSelection(sel);
        const QRect handle = panel.fillHandleRect();
        QVERIFY(!handle.isEmpty());
        QTest::mousePress(panel.viewport(), Qt::LeftButton, {}, handle.center());
        QTest::mouseMove(panel.viewport(), panel.cellCenter(0, 5));
        QTest::mouseRelease(panel.viewport(), Qt::LeftButton, {}, panel.cellCenter(0, 5));
        QCOMPARE(doc.undoStack()->count(), 1);
        QStringList got;
        for (int i = 0; i < 7; ++i)
            got << doc.currentLayer()->exposure.value(i);
        QCOMPARE(got, (QStringList { "1", "2", "1", "2", "1", "2", "" })); // No drawings 3.. exist: the pattern repeats
        QCOMPARE(doc.cellSelection().to, 5);
        // A click that does not move changes nothing and adds no undo step.
        const QRect h2 = panel.fillHandleRect();
        QVERIFY(!h2.isEmpty());
        QTest::mousePress(panel.viewport(), Qt::LeftButton, {}, h2.center());
        QTest::mouseRelease(panel.viewport(), Qt::LeftButton, {}, h2.center());
        QCOMPARE(doc.undoStack()->count(), 1);
    }

    void xsheetEndEdgeDragRipplesLaterCells()
    {
        Document doc;
        wptest::useVectorArt(doc);
        Layer *l = doc.currentLayer();
        for (const QString n : { "A", "B" }) {
            Drawing d;
            d.name = n;
            doc.setDrawing(l->uid, d, QStringLiteral("d"));
        }
        QVector<QString> exp(doc.scene().frameCount);
        exp[0] = "A";
        exp[1] = "A";
        exp[2] = "B";
        exp[3] = "B";
        doc.setExposure(l->uid, exp, QStringLiteral("exp"));
        doc.undoStack()->clear();
        AppContext ctx;
        ctx.doc = &doc;
        XsheetPanel panel(ctx);
        panel.resize(400, 600);
        panel.show();
        // The bottom border of frame 1 (end of hold A).
        const QPoint edge = panel.cellCenter(0, 1) + QPoint(0, XsheetPanel::kRowHeight / 2 - 1);
        Uid layer = 0;
        int frame = -1;
        QVERIFY(panel.rippleEdgeAt(edge, &layer, &frame));
        QCOMPARE(layer, l->uid);
        QCOMPARE(frame, 1);
        // The middle of a cell is not an edge.
        QVERIFY(!panel.rippleEdgeAt(panel.cellCenter(0, 1), nullptr, nullptr));
        QTest::mousePress(panel.viewport(), Qt::LeftButton, {}, edge);
        QTest::mouseMove(panel.viewport(), panel.cellCenter(0, 3));
        QTest::mouseRelease(panel.viewport(), Qt::LeftButton, {}, panel.cellCenter(0, 3));
        QCOMPARE(doc.undoStack()->count(), 1);
        QStringList got;
        for (int i = 0; i < 7; ++i)
            got << doc.currentLayer()->exposure.value(i);
        QCOMPARE(got, (QStringList { "A", "A", "A", "A", "B", "B", "" }));
        doc.undoStack()->undo();
        QCOMPARE(doc.currentLayer()->exposure.value(2), QStringLiteral("B"));
    }

    void overwriteCellsIsAPersistedPreference()
    {
        Preferences *prefs = Preferences::instance();
        const bool original = prefs->overwriteCells();
        auto restore = qScopeGuard([&] { prefs->setOverwriteCells(original); });
        prefs->setOverwriteCells(false);
        QVERIFY(!prefs->overwriteCells());
        QCOMPARE(prefs->settings().value(QStringLiteral("editing/overwriteCells")).toBool(), false);
        {
            MainWindow w;
            QVERIFY(!w.document()->viewOptions().overwriteCells);
            // A scene that opens later gets the preference too.
            w.document()->resetScene(Scene::createDefault());
            QVERIFY(!w.document()->viewOptions().overwriteCells);
            prefs->setOverwriteCells(true);
            QVERIFY(w.document()->viewOptions().overwriteCells);
            // The command writes the preference back.
            for (const CommandInfo &c : CommandRegistry::commands())
                if (c.id == QLatin1String("timeline.overwriteCells")) {
                    AppContext ctx;
                    ctx.doc = w.document();
                    c.run(ctx);
                    QVERIFY(!prefs->overwriteCells());
                    QVERIFY(!w.document()->viewOptions().overwriteCells);
                }
        }
        prefs->setOverwriteCells(true);
        MainWindow w2;
        QVERIFY(w2.document()->viewOptions().overwriteCells);
    }

    void holdingTheKeyFlipsAndReleasingStops()
    {
        Document doc;
        wptest::useVectorArt(doc);
        Layer *l = doc.currentLayer();
        QVector<QString> exp(doc.scene().frameCount);
        for (const QString n : { "1", "2", "3" }) {
            Drawing d;
            d.name = n;
            doc.setDrawing(l->uid, d, QStringLiteral("d"));
        }
        exp[0] = "1";
        exp[1] = "2";
        exp[2] = "3";
        doc.setExposure(l->uid, exp, QStringLiteral("exp"));
        doc.setCurrentFrame(1);
        CanvasView canvas(&doc);
        canvas.resize(300, 200);
        canvas.setHoldFlipKey(QKeySequence(QStringLiteral("\\")));
        const int undo = doc.undoStack()->count();
        QVERIFY(!canvas.isFlipping());
        QTest::keyPress(&canvas, Qt::Key_Backslash);
        QVERIFY(canvas.isFlipping());
        QVERIFY(canvas.holdFlipActive());
        QVERIFY(!canvas.isRolling());
        // Auto-repeat of the held key neither restarts nor stops it.
        QTest::simulateEvent(&canvas, true, Qt::Key_Backslash, Qt::NoModifier, QString(), true);
        QVERIFY(canvas.isFlipping());
        canvas.flipAdvance(1);
        QCOMPARE(doc.currentFrame(), 1); // The document never moves
        QTest::keyRelease(&canvas, Qt::Key_Backslash);
        QVERIFY(!canvas.isFlipping());
        QVERIFY(!canvas.holdFlipActive());
        QCOMPARE(doc.undoStack()->count(), undo);
        // The toggle still works next to it, and an unrelated key does nothing.
        QTest::keyPress(&canvas, Qt::Key_J);
        QVERIFY(!canvas.isFlipping());
        // Turning the key off disables it.
        canvas.setHoldFlipKey(QKeySequence());
        QTest::keyPress(&canvas, Qt::Key_Backslash);
        QVERIFY(!canvas.isFlipping());
        QTest::keyRelease(&canvas, Qt::Key_Backslash);
    }

    void flipHoldKeyIsAPreference()
    {
        Preferences *prefs = Preferences::instance();
        const QString original = prefs->flipHoldKey();
        auto restore = qScopeGuard([&] { prefs->setFlipHoldKey(original); });
        QCOMPARE(QKeySequence(QStringLiteral("\\")).toString(), QStringLiteral("\\"));
        prefs->setFlipHoldKey(QStringLiteral("Q"));
        QCOMPARE(prefs->flipHoldKey(), QStringLiteral("Q"));
    }

    // ---- G185: episode and cut manager ------------------------------------------------------
    void episodeFileRoundTripsAndKeepsOrder()
    {
        QTemporaryDir dir;
        io::Episode ep;
        ep.title = QStringLiteral("Episode 7");
        const QString a = writeCut(dir.path(), "a", 24, 24, 64, 36, Qt::white);
        const QString b = writeCut(dir.path(), "b", 48, 24, 64, 36, Qt::white);
        ep.cuts.push_back({ b, "002", "Genga", "see note, \"quoted\"" });
        ep.cuts.push_back({ a, "001", "", "" });
        const QString path = dir.filePath(QStringLiteral("ep.wpep"));
        QVERIFY(io::saveEpisode(ep, path));
        // Files below the episode folder are stored relative.
        const QJsonObject json = io::episodeToJson(ep, dir.path());
        QCOMPARE(json["cuts"].toArray()[0].toObject()["file"].toString(), QStringLiteral("b.wpro"));
        io::Episode back;
        QString err;
        QVERIFY2(io::loadEpisode(path, &back, &err), qPrintable(err));
        QCOMPARE(back.title, ep.title);
        QCOMPARE(back.cuts.size(), 2);
        QCOMPARE(back.cuts[0].cutNumber, QStringLiteral("002"));
        QCOMPARE(back.cuts[0].status, QStringLiteral("Genga"));
        QCOMPARE(back.cuts[0].notes, ep.cuts[0].notes);
        QCOMPARE(back.cuts[1].cutNumber, QStringLiteral("001"));
        QCOMPARE(io::resolveCutPath(dir.path(), back.cuts[0].file), QDir::cleanPath(b));
        QCOMPARE(back.nextCutNumber(), QStringLiteral("003"));
    }

    void episodeParserRejectsHostileFiles()
    {
        QTemporaryDir dir;
        auto write = [&](const QByteArray &data) {
            const QString p = dir.filePath(QStringLiteral("x.wpep"));
            QFile f(p);
            f.open(QIODevice::WriteOnly | QIODevice::Truncate);
            f.write(data);
            return p;
        };
        io::Episode ep;
        QString err;
        QVERIFY(!io::loadEpisode(write("not json"), &ep, &err));
        QVERIFY(!io::loadEpisode(write("{\"format\":\"other\"}"), &ep, &err));
        QVERIFY(!io::loadEpisode(write("{\"format\":\"wpep\",\"version\":99,\"cuts\":[]}"), &ep, &err));
        QJsonArray many;
        for (int i = 0; i < io::kMaxEpisodeCuts + 1; ++i)
            many.append(QJsonObject { { "file", "a.wpro" } });
        QVERIFY(!io::loadEpisode(write(QJsonDocument(QJsonObject { { "format", "wpep" }, { "cuts", many } }).toJson()), &ep, &err));
        // Cuts without a file are dropped; long strings are bounded.
        const QString longText(100000, QLatin1Char('x'));
        const QByteArray ok = QJsonDocument(QJsonObject { { "format", "wpep" },
                                                 { "cuts", QJsonArray { QJsonObject { { "file", "a.wpro" }, { "notes", longText } }, QJsonObject { { "cut", "9" } }, 5 } } })
                                  .toJson();
        QVERIFY(io::loadEpisode(write(ok), &ep, &err));
        QCOMPARE(ep.cuts.size(), 1);
        QVERIFY(ep.cuts[0].notes.size() <= 4096);
        QVERIFY(!io::loadEpisode(dir.filePath(QStringLiteral("missing.wpep")), &ep, &err));
    }

    void summarySheetListsCutsWithDurations()
    {
        QTemporaryDir dir;
        io::Episode ep;
        ep.title = QStringLiteral("Ep");
        ep.cuts.push_back({ writeCut(dir.path(), "c1", 36, 24, 64, 36, Qt::white), "001", "Done", "" });
        ep.cuts.push_back({ writeCut(dir.path(), "c2", 60, 24, 64, 36, Qt::white), "002", "", "a,b" });
        ep.cuts.push_back({ dir.filePath(QStringLiteral("missing.wpro")), "003", "", "" });
        QVector<io::EpisodeCutInfo> infos;
        for (const io::EpisodeCut &c : ep.cuts)
            infos.push_back(io::inspectCut(c.file));
        QVERIFY(infos[0].ok && infos[1].ok);
        QVERIFY(!infos[2].ok);
        QCOMPARE(infos[0].frames, 36);
        QCOMPARE(infos[1].frames, 60);
        QCOMPARE(infos[0].width, 64);
        QCOMPARE(io::formatDuration(36, 24), QStringLiteral("0:01+12"));
        QCOMPARE(io::formatDuration(60 * 24 + 5, 24), QStringLiteral("1:00+05"));
        const QString csv = io::summaryCsv(ep, infos);
        const QStringList lines = csv.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
        QCOMPARE(lines.size(), 5); // Header + 3 cuts + total
        QCOMPARE(lines[1], QStringLiteral("001,c1.wpro,Done,36,1.50,0:01+12,"));
        QCOMPARE(lines[2], QStringLiteral("002,c2.wpro,,60,2.50,0:02+12,\"a,b\""));
        QCOMPARE(lines[3], QStringLiteral("003,missing.wpro,,,,,"));
        QCOMPARE(lines[4], QStringLiteral("Total,,,96,4.00,0:04+00,"));
        const QString text = io::summaryText(ep, infos);
        QVERIFY(text.contains(QStringLiteral("Total: 3 cuts, 96 frames, 4.00 s")));
    }

    void managerAddsRemovesReordersAndShowsThumbnails()
    {
        QTemporaryDir dir;
        EpisodeManagerDialog dlg;
        const QString a = writeCut(dir.path(), "a", 12, 24, 64, 36, Qt::red);
        const QString b = writeCut(dir.path(), "b", 24, 24, 64, 36, Qt::blue);
        const QString c = writeCut(dir.path(), "c", 6, 24, 64, 36, Qt::green);
        QCOMPARE(dlg.addCut(a), 0);
        QCOMPARE(dlg.addCut(b), 1);
        QCOMPARE(dlg.addCut(c), 2);
        QVERIFY(dlg.waitForInfo());
        QCOMPARE(dlg.episode().cuts[2].cutNumber, QStringLiteral("003"));
        QCOMPARE(dlg.infos().size(), 3);
        QCOMPARE(dlg.infos()[1].frames, 24);
        QVERIFY(!dlg.infos()[0].thumbnail.isNull());
        // Thumbnails are the first frame: a red, a blue cut.
        QCOMPARE(dlg.infos()[0].thumbnail.pixelColor(5, 5), QColor(Qt::red));
        QCOMPARE(dlg.infos()[1].thumbnail.pixelColor(5, 5), QColor(Qt::blue));
        QVERIFY(dlg.moveCut(2, -1));
        QCOMPARE(QFileInfo(dlg.episode().cuts[1].file).fileName(), QStringLiteral("c.wpro"));
        QCOMPARE(dlg.infos()[1].frames, 6); // Info moved with the cut
        QVERIFY(!dlg.moveCut(0, -1));
        QVERIFY(!dlg.moveCut(2, 1));
        dlg.setCutField(1, QStringLiteral("010"), QStringLiteral("Douga"), QStringLiteral("hi"));
        QVERIFY(dlg.removeCut(0));
        QCOMPARE(dlg.episode().cuts.size(), 2);
        QCOMPARE(dlg.episode().cuts[0].cutNumber, QStringLiteral("010"));
        QVERIFY(!dlg.removeCut(5));
        QVERIFY(dlg.waitForInfo());
        QVERIFY(dlg.summaryText().contains(QStringLiteral("Total: 2 cuts, 30 frames")));
        // Save and reopen.
        const QString path = dir.filePath(QStringLiteral("ep.wpep"));
        QVERIFY(dlg.isModified());
        QVERIFY(dlg.saveEpisodeTo(path));
        QVERIFY(!dlg.isModified());
        EpisodeManagerDialog dlg2;
        QVERIFY(dlg2.openEpisode(path));
        QVERIFY(dlg2.waitForInfo());
        QCOMPARE(dlg2.episode().cuts.size(), 2);
        QCOMPARE(dlg2.episode().cuts[0].status, QStringLiteral("Douga"));
        QCOMPARE(dlg2.infos()[1].frames, 24);
        QSignalSpy open(&dlg2, &EpisodeManagerDialog::openCutRequested);
        QVERIFY(open.isValid());
    }

    void batchRenderPerCutWritesSequencesInOrder()
    {
        QTemporaryDir dir;
        io::Episode ep;
        ep.cuts.push_back({ writeCut(dir.path(), "a", 3, 24, 32, 18, Qt::red), "001", "", "" });
        ep.cuts.push_back({ writeCut(dir.path(), "b", 2, 24, 32, 18, Qt::blue), "002", "", "" });
        io::EpisodeRenderSettings s;
        s.mode = io::EpisodeRenderSettings::Mode::PerCut;
        s.format = io::ExportFormat::PngSequence;
        s.output = dir.filePath(QStringLiteral("out"));
        QVector<QPair<int, int>> progress;
        const io::EpisodeRenderResult r = io::renderEpisode(ep, dir.path(), s, [&](int d, int t) {
            progress.push_back({ d, t });
            return true;
        });
        QVERIFY2(r.ok, qPrintable(r.error));
        QCOMPARE(r.cutsDone, 2);
        QCOMPARE(r.framesWritten, 5);
        QVERIFY(!progress.isEmpty());
        QCOMPARE(progress.last(), (QPair<int, int>(5, 5)));
        for (int i = 1; i < progress.size(); ++i)
            QVERIFY(progress[i].first >= progress[i - 1].first);
        const QDir out(s.output);
        const QStringList files = out.entryList({ "*.png" }, QDir::Files, QDir::Name);
        QCOMPARE(files.size(), 5);
        QVERIFY(files.first().startsWith(QStringLiteral("c001_001")));
        QVERIFY(files.last().startsWith(QStringLiteral("c002_002")));
        QCOMPARE(QImage(out.filePath(files.first())).pixelColor(2, 2), QColor(Qt::red));
        QCOMPARE(QImage(out.filePath(files.last())).pixelColor(2, 2), QColor(Qt::blue));
        // Cancelling stops early and reports it.
        const io::EpisodeRenderResult c = io::renderEpisode(
            ep, dir.path(), s, [](int d, int) { return d < 1; });
        QVERIFY(c.cancelled);
        QVERIFY(!c.ok);
        // Errors: a missing cut, an empty episode, a non-video one-file render.
        io::Episode bad = ep;
        bad.cuts.push_back({ dir.filePath(QStringLiteral("gone.wpro")), "003", "", "" });
        QVERIFY(!io::renderEpisode(bad, dir.path(), s).ok);
        QVERIFY(!io::renderEpisode(io::Episode(), dir.path(), s).ok);
        s.mode = io::EpisodeRenderSettings::Mode::OneVideo;
        const io::EpisodeRenderResult nv = io::renderEpisode(ep, dir.path(), s);
        QVERIFY(!nv.ok);
    }

    void oneVideoKeepsRunningTimeOfAMixedRateCut()
    {
        const QString ffmpeg = io::findFfmpeg();
        if (ffmpeg.isEmpty())
            QSKIP("ffmpeg not available");
        QTemporaryDir dir;
        io::Episode ep;
        ep.cuts.push_back({ writeCut(dir.path(), "a", 24, 24, 64, 36, Qt::red), "001", "", "" });
        ep.cuts.push_back({ writeCut(dir.path(), "b", 12, 12, 64, 36, Qt::blue), "002", "", "" });
        io::EpisodeRenderSettings s;
        s.mode = io::EpisodeRenderSettings::Mode::OneVideo;
        s.output = dir.filePath(QStringLiteral("mixed.mp4"));
        int lastTotal = 0;
        const io::EpisodeRenderResult r = io::renderEpisode(ep, dir.path(), s, [&](int, int t) {
            lastTotal = t;
            return true;
        });
        QVERIFY2(r.ok, qPrintable(r.error));
        // 24 frames at 24 fps (1 s) + 12 frames at 12 fps (1 s) = 48 frames at 24 fps.
        QCOMPARE(r.framesWritten, 48);
        QCOMPARE(lastTotal, 48);
    }

    void removingACutDoesNotReinspectTheOthersAndDestructionJoinsWorkers()
    {
        QTemporaryDir dir;
        EpisodeManagerDialog dlg;
        dlg.addCut(writeCut(dir.path(), "a", 6, 24, 64, 36, Qt::red));
        dlg.addCut(writeCut(dir.path(), "b", 7, 24, 64, 36, Qt::blue));
        QVERIFY(dlg.waitForInfo());
        QVERIFY(dlg.removeCut(0));
        QVERIFY(!dlg.infoPending()); // Nothing was started for the remaining cut
        QCOMPARE(dlg.infos().size(), 1);
        QCOMPARE(dlg.infos()[0].frames, 7);
        // A dialog destroyed while an inspect worker is still running joins it.
        auto *tmp = new EpisodeManagerDialog;
        tmp->addCut(writeCut(dir.path(), "c", 6, 24, 64, 36, Qt::green));
        QVERIFY(tmp->infoPending());
        delete tmp;
    }

    void batchRenderOneVideoJoinsAllCutsOnAWorker()
    {
        const QString ffmpeg = io::findFfmpeg();
        const QString probe = QStandardPaths::findExecutable(QStringLiteral("ffprobe"));
        if (ffmpeg.isEmpty() || probe.isEmpty())
            QSKIP("ffmpeg / ffprobe not available");
        QTemporaryDir dir;
        EpisodeManagerDialog dlg;
        dlg.addCut(writeCut(dir.path(), "a", 6, 24, 64, 36, Qt::red));
        dlg.addCut(writeCut(dir.path(), "b", 4, 24, 64, 36, Qt::blue));
        QVERIFY(dlg.waitForInfo());
        io::EpisodeRenderSettings s;
        s.mode = io::EpisodeRenderSettings::Mode::OneVideo;
        s.format = io::ExportFormat::VideoMp4;
        s.output = dir.filePath(QStringLiteral("episode.mp4"));
        QSignalSpy progress(&dlg, &EpisodeManagerDialog::renderProgress);
        QSignalSpy finished(&dlg, &EpisodeManagerDialog::renderFinished);
        QString err;
        QVERIFY(dlg.startRender(s, &err));
        QVERIFY(dlg.renderRunning());
        QVERIFY(!dlg.startRender(s, &err)); // Only one at a time
        QVERIFY(dlg.waitForRender());
        QCOMPARE(finished.count(), 1);
        QVERIFY2(dlg.lastRender().ok, qPrintable(dlg.lastRender().error));
        QVERIFY(progress.count() >= 1);
        QCOMPARE(dlg.lastRender().framesWritten, 10);
        QProcess p;
        p.start(probe, { "-v", "error", "-count_frames", "-select_streams", "v:0", "-show_entries",
                           "stream=nb_read_frames", "-of", "csv=p=0", s.output });
        QVERIFY(p.waitForFinished(20000));
        QCOMPARE(QString::fromLocal8Bit(p.readAllStandardOutput()).trimmed(), QStringLiteral("10"));
    }
};

QTEST_MAIN(TestWorkspaceCsp)
#include "tst_workspace_csp.moc"
