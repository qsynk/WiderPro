// Scan clean-up and paint checks (roadmap G120, G121, G122, G123, G124, G127):
// peg-hole autocentering, scan line clean-up, colour line separation, the
// paint check views, the colour model sheet and auto-colour of in-betweens.

#include "TestSupport.h"
#include "canvas/CanvasView.h"
#include "core/Document.h"
#include "io/ProjectIO.h"
#include "panels/colourmodel/ColourModelOps.h"
#include "render/Renderer.h"
#include "tools/drawing/TraceLines.h"
#include "tools/inkpaint/AutoColour.h"
#include "tools/scan/ScanOps.h"

#include <QCoreApplication>
#include <QPainter>
#include <QSettings>
#include <QTemporaryDir>
#include <QTest>
#include <QUndoStack>

#include <cmath>

using namespace wp;
namespace sc = wp::scan;
using wp::fillops::ApplyTo;

namespace {

// ---- helpers -------------------------------------------------------------------

// A scan with peg holes: paper (white), dark holes, a line drawing in the
// middle; shifted by `offset` and turned by `rot` degrees about the centre.
QImage pegScan(int w, int h, const QVector<QPointF> &holes, double holeR, bool acme,
    const QPointF &offset = {}, double rot = 0.0)
{
    QImage img(w, h, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::white);
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.translate(offset);
    p.translate(w / 2.0, h / 2.0);
    p.rotate(rot);
    p.translate(-w / 2.0, -h / 2.0);
    p.setPen(Qt::NoPen);
    p.setBrush(Qt::black);
    for (const QPointF &c : holes) {
        if (acme)
            p.drawRoundedRect(QRectF(c.x() - holeR * 1.5, c.y() - holeR, holeR * 3, holeR * 2),
                holeR * 0.8, holeR * 0.8);
        else
            p.drawEllipse(c, holeR, holeR);
    }
    p.setPen(QPen(Qt::black, 4));
    p.drawLine(QPointF(w * 0.3, h * 0.5), QPointF(w * 0.7, h * 0.7)); // Some line art
    return img;
}

QVector<QPointF> threeHoles(int w, double y)
{
    return { QPointF(w * 0.25, y), QPointF(w * 0.5, y), QPointF(w * 0.75, y) };
}

// A bitmap drawing layer: one drawing per image, exposed on consecutive
// frames; the images sit on `art`, centred on the origin.
Layer *scanLayer(Document &doc, const QVector<QImage> &images, ArtLayer art = ArtLayer::Line)
{
    Layer *l = doc.addLayer(LayerType::Drawing);
    doc.setCurrentLayer(l->uid);
    doc.setCurrentArtLayer(art);
    for (int i = 0; i < images.size(); ++i) {
        const QString name = doc.createDrawing(l->uid, i);
        BitmapCanvas &b = l->findDrawing(name)->layer(art).bitmap;
        b.setImage(images[i]);
        b.origin = QPointF(-images[i].width() / 2.0, -images[i].height() / 2.0);
        b.scale = 1.0;
    }
    doc.setCurrentFrame(0);
    doc.notifyLayersChanged();
    return l;
}

QColor pixelAtStage(const BitmapCanvas &bm, double x, double y)
{
    const QPointF p = bm.toPixel(QPointF(x + 0.5, y + 0.5));
    const int px = int(std::floor(p.x())), py = int(std::floor(p.y()));
    if (bm.isNull() || px < 0 || py < 0 || px >= bm.width() || py >= bm.height())
        return QColor(0, 0, 0, 0);
    return bm.image().pixelColor(px, py);
}

VectorStroke rectStroke(const QRectF &r, ColorId color, StrokeType type = StrokeType::Pencil)
{
    VectorStroke s;
    s.uid = newUid();
    s.type = type;
    s.width = 4;
    s.minWidth = 4;
    s.color = color;
    s.closed = true;
    s.smooth = false;
    for (const QPointF &p : { r.topLeft(), r.topRight(), r.bottomRight(), r.bottomLeft() }) {
        StrokePoint sp;
        sp.pos = p;
        s.points.push_back(sp);
    }
    return s;
}

FillRegion rectFill(const QRectF &r, ColorId color)
{
    FillRegion f;
    f.uid = newUid();
    f.color = color;
    f.path.addRect(r);
    return f;
}

ColorId solid(const Document &doc, const QColor &c)
{
    for (const Palette &p : doc.scene().palettes.palettes)
        for (const Swatch &s : p.swatches)
            if (s.type == Swatch::Type::Solid && s.color == c)
                return s.id;
    return 0;
}

ColorId addSwatch(Document &doc, const QString &name, const QColor &c)
{
    ColorId id = 0;
    doc.modifyPalettes(QStringLiteral("add"), [&](PaletteList &pl) { id = pl.palettes[0].addSolid(name, c); });
    return id;
}

} // namespace

class TestScanCheck : public QObject {
    Q_OBJECT

private slots:
    void initTestCase()
    {
        QCoreApplication::setOrganizationName(QStringLiteral("wp-scan-test"));
        QCoreApplication::setApplicationName(QStringLiteral("wp-scan-test"));
    }

    // ---- G120 peg holes ----------------------------------------------------------

    void detectsRoundThreeHoles()
    {
        const QImage img = pegScan(800, 600, threeHoles(800, 40), 20, false);
        sc::PegOptions o;
        const sc::PegDetection d = sc::detectPegHoles(img, o);
        QVERIFY(d.found);
        QCOMPARE(d.holes.size(), 3);
        QVERIFY(std::abs(d.centre.x() - 400.0) < 1.0);
        QVERIFY(std::abs(d.centre.y() - 40.0) < 1.0);
        QVERIFY(std::abs(d.angleDeg) < 0.1);
    }

    void detectsTiltedHolesAtTheBottom()
    {
        // Holes 20 px lower on the right: atan(20 / 400) = 2.862 degrees.
        const QVector<QPointF> holes { { 200, 540 }, { 400, 550 }, { 600, 560 } };
        const QImage img = pegScan(800, 600, holes, 18, false);
        sc::PegOptions o;
        o.edge = sc::PegEdge::Bottom;
        const sc::PegDetection d = sc::detectPegHoles(img, o);
        QVERIFY(d.found);
        QVERIFY(std::abs(d.angleDeg - 2.862) < 0.2);
        QVERIFY(std::abs(d.centre.y() - 550.0) < 1.0);
        // Searching the wrong edge finds nothing.
        o.edge = sc::PegEdge::Top;
        QVERIFY(!sc::detectPegHoles(img, o).found);
    }

    void detectsTwoHoleAndAcmeLayouts()
    {
        const QVector<QPointF> two { { 250, 50 }, { 550, 50 } };
        sc::PegOptions o;
        o.layout = sc::PegLayout::TwoHole;
        sc::PegDetection d = sc::detectPegHoles(pegScan(800, 600, two, 20, false), o);
        QVERIFY(d.found);
        QCOMPARE(d.holes.size(), 2);
        QVERIFY(std::abs(d.centre.x() - 400.0) < 1.0);
        // Acme slots are wider than tall.
        o = sc::PegOptions();
        o.shape = sc::PegShape::Acme;
        d = sc::detectPegHoles(pegScan(800, 600, threeHoles(800, 45), 14, true), o);
        QVERIFY(d.found);
        QVERIFY(std::abs(d.centre.x() - 400.0) < 1.0);
        // Round detection rejects the wide slots.
        QVERIFY(!sc::detectPegHoles(pegScan(800, 600, threeHoles(800, 45), 14, true), sc::PegOptions()).found);
    }

    void noHolesNoDetectionAndTransparentLook()
    {
        QImage blank(600, 400, QImage::Format_ARGB32_Premultiplied);
        blank.fill(Qt::white);
        const sc::PegDetection d = sc::detectPegHoles(blank, sc::PegOptions());
        QVERIFY(!d.found);
        QVERIFY(!d.error.isEmpty());
        // Transparent holes in a paper scan.
        QImage img(800, 600, QImage::Format_ARGB32_Premultiplied);
        img.fill(Qt::white);
        QPainter p(&img);
        p.setCompositionMode(QPainter::CompositionMode_Clear);
        p.setPen(Qt::NoPen);
        p.setBrush(Qt::black);
        for (const QPointF &c : threeHoles(800, 40))
            p.drawEllipse(c, 20, 20);
        p.end();
        sc::PegOptions o;
        o.look = sc::HoleLook::Transparent;
        QVERIFY(sc::detectPegHoles(img, o).found);
        o.look = sc::HoleLook::Dark; // They are not dark
        QVERIFY(!sc::detectPegHoles(img, o).found);
    }

    void alignsDrawingsToTheReferenceInOneUndoStep()
    {
        Document doc;
        const QVector<QPointF> holes = threeHoles(800, 40);
        QVector<QImage> imgs { pegScan(800, 600, holes, 20, false),
            pegScan(800, 600, holes, 20, false, QPointF(13, 9), 2.0),
            pegScan(800, 600, holes, 20, false, QPointF(-11, 14), -1.5) };
        Layer *l = scanLayer(doc, imgs);
        sc::PegAlignOptions opt;
        const auto ref = sc::currentCentreLocal(doc, opt.peg);
        QVERIFY(ref.has_value());
        opt.reference = *ref;
        const int before = doc.undoStack()->count();
        const sc::ScanReport r = sc::alignPegHoles(doc, ApplyTo::AllDrawings, opt);
        QVERIFY2(r.applied, qPrintable(r.message));
        QCOMPARE(doc.undoStack()->count(), before + 1); // One step for the batch
        for (int i = 0; i < 3; ++i) {
            const BitmapCanvas &bm = l->drawingAt(i)->layer(ArtLayer::Line).bitmap;
            const sc::PegDetection d = sc::detectPegHoles(bm.image(), opt.peg);
            QVERIFY(d.found);
            const QPointF c = bm.toLocal(d.centre);
            QVERIFY2(std::abs(c.x() - ref->x()) < 1.5 && std::abs(c.y() - ref->y()) < 1.5,
                qPrintable(QStringLiteral("drawing %1 at %2,%3 want %4,%5")
                               .arg(i).arg(c.x()).arg(c.y()).arg(ref->x()).arg(ref->y())));
            QVERIFY(std::abs(d.angleDeg) < 0.4);
        }
        // The drawing that was already in place kept its pixels.
        QCOMPARE(l->drawingAt(0)->layer(ArtLayer::Line).bitmap.size(), QSize(800, 600));
        doc.undoStack()->undo();
        const BitmapCanvas &back = l->drawingAt(1)->layer(ArtLayer::Line).bitmap;
        QCOMPARE(back.size(), QSize(800, 600));
        QCOMPARE(back.image(), imgs[1]);
        // Aligned again: nothing changes, no undo entry.
        doc.undoStack()->redo();
        const int steps = doc.undoStack()->count();
        const sc::ScanReport again = sc::alignPegHoles(doc, ApplyTo::AllDrawings, opt);
        QVERIFY(!again.applied);
        QCOMPARE(doc.undoStack()->count(), steps);
    }

    void pegAlignSkipsDrawingsWithoutHoles()
    {
        Document doc;
        QImage plain(800, 600, QImage::Format_ARGB32_Premultiplied);
        plain.fill(Qt::white);
        Layer *l = scanLayer(doc, { pegScan(800, 600, threeHoles(800, 40), 20, false),
                                      plain, pegScan(800, 600, threeHoles(800, 40), 20, false, QPointF(8, 5)) });
        sc::PegAlignOptions opt;
        opt.reference = *sc::currentCentreLocal(doc, opt.peg);
        const sc::ScanReport r = sc::alignPegHoles(doc, ApplyTo::AllDrawings, opt);
        QVERIFY2(r.applied, qPrintable(r.message));
        QCOMPARE(r.done, 1);
        QCOMPARE(r.skipped, 1);
        QCOMPARE(l->drawingAt(1)->layer(ArtLayer::Line).bitmap.image(), plain);
    }

    void pegPreviewMarksHoles()
    {
        const QImage img = pegScan(800, 600, threeHoles(800, 40), 20, false);
        sc::PegOptions o;
        const sc::PegDetection d = sc::detectPegHoles(img, o);
        const QImage prev = sc::pegPreview(img, o, d, QPointF(400, 40));
        QCOMPARE(prev.size(), img.size());
        QVERIFY(prev != img);
        // The unmarked paper far from the band is untouched.
        QCOMPARE(prev.pixel(700, 500), img.pixel(700, 500));
    }

    // ---- G121 scan clean-up -----------------------------------------------------

    void cleanScanRemovesPaperAndKeepsLines()
    {
        QImage scan(40, 20, QImage::Format_ARGB32_Premultiplied);
        scan.fill(qRgb(240, 240, 240)); // Paper
        QPainter p(&scan);
        p.fillRect(5, 5, 20, 3, QColor(30, 30, 30)); // A line
        p.fillRect(5, 12, 20, 3, QColor(130, 130, 130)); // A faint line
        p.end();
        sc::CleanOptions o; // black 40, white 225
        const QImage out = sc::cleanScan(scan, o);
        QCOMPARE(out.size(), scan.size());
        QCOMPARE(qAlpha(out.pixel(35, 1)), 0); // Paper is transparent
        QCOMPARE(out.pixelColor(10, 6).alpha(), 255); // Dark line is solid
        QCOMPARE(out.pixelColor(10, 6).red(), 0); // Drawn in black
        // Mid grey: v = (130 - 40) / 185 -> 124, alpha 131.
        QCOMPARE(out.pixelColor(10, 13).alpha(), 131);
    }

    void cleanScanDarkenSharpenBinarise()
    {
        QImage scan(8, 8, QImage::Format_ARGB32_Premultiplied);
        scan.fill(qRgb(130, 130, 130));
        sc::CleanOptions o;
        const int base = sc::cleanScan(scan, o).pixelColor(3, 3).alpha();
        o.darkness = 50; // gamma 2: lighter value is pushed down, line gets darker
        QVERIFY(sc::cleanScan(scan, o).pixelColor(3, 3).alpha() > base);
        o.darkness = 0;
        o.binarise = true;
        o.softness = 0;
        o.threshold = 128;
        QCOMPARE(sc::cleanScan(scan, o).pixelColor(3, 3).alpha(), 255);
        o.threshold = 140;
        QCOMPARE(sc::cleanScan(scan, o).pixelColor(3, 3).alpha(), 0);
        // Soft threshold keeps intermediate alpha: (131 - 104) * 255 / 48 = 143.
        o.threshold = 128;
        o.softness = 24;
        QCOMPARE(sc::cleanScan(scan, o).pixelColor(3, 3).alpha(), 143);
        // Unsharp mask: an edge gets steeper (a pixel next to a dark line gets lighter).
        QImage edge(20, 4, QImage::Format_ARGB32_Premultiplied);
        edge.fill(qRgb(200, 200, 200));
        QPainter p(&edge);
        p.fillRect(10, 0, 10, 4, QColor(80, 80, 80));
        p.end();
        sc::CleanOptions plain;
        plain.blackPoint = 0;
        plain.whitePoint = 255;
        sc::CleanOptions sharp = plain;
        sharp.sharpen = 200;
        sharp.sharpenRadius = 2;
        const int a0 = sc::cleanScan(edge, plain).pixelColor(9, 1).alpha();
        const int a1 = sc::cleanScan(edge, sharp).pixelColor(9, 1).alpha();
        QVERIFY2(a1 < a0, "the light side of the edge gets lighter");
    }

    void cleanScanDespeckle()
    {
        QImage scan(60, 30, QImage::Format_ARGB32_Premultiplied);
        scan.fill(Qt::white);
        QPainter p(&scan);
        p.fillRect(10, 10, 40, 4, Qt::black); // Line, 160 px
        p.fillRect(3, 3, 2, 2, Qt::black); // Speck, 4 px
        p.end();
        sc::CleanOptions o;
        QCOMPARE(sc::cleanScan(scan, o).pixelColor(3, 3).alpha(), 255);
        o.despeckle = 6;
        const QImage out = sc::cleanScan(scan, o);
        QCOMPARE(out.pixelColor(3, 3).alpha(), 0);
        QCOMPARE(out.pixelColor(20, 11).alpha(), 255);
    }

    void cleanScansWritesTheLineArtLayerInOneStep()
    {
        Document doc;
        QImage scan(40, 20, QImage::Format_ARGB32_Premultiplied);
        scan.fill(qRgb(245, 245, 245));
        QPainter p(&scan);
        p.fillRect(5, 5, 20, 3, QColor(20, 20, 20));
        p.end();
        // The scan sits on the Underlay; the result goes to the Line art layer.
        Layer *l = scanLayer(doc, { scan, scan }, ArtLayer::Underlay);
        sc::CleanOptions o;
        const int before = doc.undoStack()->count();
        const sc::ScanReport r = sc::cleanScans(doc, ApplyTo::AllDrawings, o);
        QVERIFY2(r.applied, qPrintable(r.message));
        QCOMPARE(doc.undoStack()->count(), before + 1);
        for (int i = 0; i < 2; ++i) {
            const Drawing *d = l->drawingAt(i);
            QCOMPARE(d->layer(ArtLayer::Line).bitmap.image().pixelColor(10, 6).alpha(), 255);
            QCOMPARE(d->layer(ArtLayer::Line).bitmap.image().pixelColor(30, 2).alpha(), 0);
            QCOMPARE(d->layer(ArtLayer::Underlay).bitmap.image(), scan); // Source kept
        }
        doc.undoStack()->undo();
        QVERIFY(l->drawingAt(0)->layer(ArtLayer::Line).bitmap.isNull());
    }

    void cleanPresetsRoundTrip()
    {
        QTemporaryDir dir;
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, dir.path());
        sc::CleanOptions o;
        o.whitePoint = 200;
        o.darkness = 33;
        o.binarise = true;
        o.softness = 5;
        o.lineColour = QColor(10, 20, 30);
        QVERIFY(sc::saveCleanPreset(QStringLiteral("Pencil"), o));
        QVERIFY(sc::cleanPresetNames().contains(QStringLiteral("Pencil")));
        const auto back = sc::loadCleanPreset(QStringLiteral("Pencil"));
        QVERIFY(back.has_value());
        QCOMPARE(back->whitePoint, 200);
        QCOMPARE(back->darkness, 33);
        QVERIFY(back->binarise);
        QCOMPARE(back->softness, 5);
        QCOMPARE(back->lineColour, QColor(10, 20, 30));
        QVERIFY(!sc::saveCleanPreset(QStringLiteral("a/b"), o));
        sc::deleteCleanPreset(QStringLiteral("Pencil"));
        QVERIFY(!sc::loadCleanPreset(QStringLiteral("Pencil")).has_value());
        // Hostile values are clamped.
        QVariantMap m = sc::cleanOptionsToMap(o);
        m["whitePoint"] = 99999;
        m["sharpenRadius"] = -4;
        const sc::CleanOptions c = sc::cleanOptionsFromMap(m);
        QCOMPARE(c.whitePoint, 255);
        QCOMPARE(c.sharpenRadius, 1);
    }

    // ---- G122 colour line separation -------------------------------------------------

    void classifiesPencilColours()
    {
        sc::SeparateOptions o;
        int s = 0;
        QCOMPARE(sc::classifyLinePixel(qRgb(230, 40, 40), o, &s), sc::LineClass::Red);
        QVERIFY(s > 180);
        QCOMPARE(sc::classifyLinePixel(qRgb(40, 70, 230), o, &s), sc::LineClass::Blue);
        QCOMPARE(sc::classifyLinePixel(qRgb(40, 200, 60), o, &s), sc::LineClass::Green);
        QCOMPARE(sc::classifyLinePixel(qRgb(20, 20, 20), o, &s), sc::LineClass::Line);
        QVERIFY(s > 200);
        QCOMPARE(sc::classifyLinePixel(qRgb(128, 128, 128), o, &s), sc::LineClass::Line);
        QCOMPARE(sc::classifyLinePixel(qRgb(250, 250, 250), o, &s), sc::LineClass::None); // Paper
        // Orange matches no rule: grey line art, or dropped.
        QCOMPARE(sc::classifyLinePixel(qRgb(255, 140, 0), o, &s), sc::LineClass::Line);
        o.keepOther = false;
        QCOMPARE(sc::classifyLinePixel(qRgb(255, 140, 0), o, &s), sc::LineClass::None);
        // A disabled rule sends that colour to the line art.
        o = sc::SeparateOptions();
        o.red.enabled = false;
        QCOMPARE(sc::classifyLinePixel(qRgb(230, 40, 40), o, &s), sc::LineClass::Line);
        // The tolerance is configurable.
        o = sc::SeparateOptions();
        o.red.tolerance = 5;
        QCOMPARE(sc::classifyLinePixel(qRgb(230, 90, 40), o, &s), sc::LineClass::Line); // Hue ~ 16
    }

    void separatesColourLinesIntoTheTraceSubLayer()
    {
        Document doc;
        QImage scan(60, 20, QImage::Format_ARGB32_Premultiplied);
        scan.fill(qRgb(250, 250, 250));
        QPainter p(&scan);
        p.fillRect(2, 2, 8, 8, QColor(230, 40, 40));
        p.fillRect(14, 2, 8, 8, QColor(40, 70, 230));
        p.fillRect(26, 2, 8, 8, QColor(40, 200, 60));
        p.fillRect(38, 2, 8, 8, QColor(20, 20, 20));
        p.fillRect(50, 2, 8, 8, QColor(128, 128, 128));
        p.end();
        Layer *l = scanLayer(doc, { scan });
        QVERIFY(l->subLayers.isEmpty());
        const int before = doc.undoStack()->count();
        const sc::ScanReport r = sc::separateColourLinesInDocument(
            doc, ApplyTo::Current, sc::SeparateOptions());
        QVERIFY2(r.applied, qPrintable(r.message));
        QCOMPARE(r.primary, 3 * 64);
        QCOMPARE(doc.undoStack()->count(), before + 1); // Swatches, sub-layer, drawing: one step
        const SubLayerDef *trace = nullptr;
        for (const SubLayerDef &d : l->subLayers)
            if (d.role == SubLayerDef::Role::ColourTrace)
                trace = &d;
        QVERIFY(trace);
        const Drawing *d = l->drawingAt(0);
        const BitmapCanvas &tb = d->subArt.at(trace->uid).bitmap;
        const BitmapCanvas &line = d->layer(ArtLayer::Line).bitmap;
        const PaletteList &pl = doc.scene().palettes;
        const tracelines::Colours swatches = tracelines::ensureSwatches(&doc);
        QVERIFY(swatches.red && swatches.blue && swatches.green);
        auto at = [&](const BitmapCanvas &bm, int x, int y) {
            return pixelAtStage(bm, bm.origin.x() + x, bm.origin.y() + y);
        };
        QCOMPARE(at(tb, 5, 5).rgb(), pl.colorOf(swatches.red).rgb());
        QCOMPARE(at(tb, 17, 5).rgb(), pl.colorOf(swatches.blue).rgb());
        QCOMPARE(at(tb, 29, 5).rgb(), pl.colorOf(swatches.green).rgb());
        QCOMPARE(at(tb, 41, 5).alpha(), 0); // Black is not colour trace
        QCOMPARE(at(line, 5, 5).alpha(), 0); // Red is not line art
        QVERIFY(at(line, 41, 5).alpha() >= 230);
        QVERIFY(at(line, 53, 5).alpha() > 100 && at(line, 53, 5).alpha() < 140); // Grey
        QCOMPARE(at(line, 20, 15).alpha(), 0); // Paper
        doc.undoStack()->undo();
        QVERIFY(l->subLayers.isEmpty());
        QVERIFY(l->drawingAt(0)->layer(ArtLayer::Line).bitmap.image() == scan);
    }

    void batchesRunOnTheWorkerAndApplyInOneStep()
    {
        Document doc;
        QImage scan(40, 20, QImage::Format_ARGB32_Premultiplied);
        scan.fill(qRgb(245, 245, 245));
        QPainter p(&scan);
        p.fillRect(5, 5, 20, 3, QColor(230, 40, 40));
        p.fillRect(5, 12, 20, 3, QColor(20, 20, 20));
        p.end();
        Layer *l = scanLayer(doc, { scan, scan, scan });
        const int before = doc.undoStack()->count();
        bool cleaned = false, separated = false;
        sc::CleanOptions keep;
        keep.keepColour = true;
        QVERIFY(sc::cleanScansAsync(doc, ApplyTo::AllDrawings, keep,
            [&](const sc::ScanReport &r) { cleaned = r.applied && r.done == 3; }));
        QVERIFY(fillops::AsyncQueue::instance().waitIdle());
        QVERIFY(cleaned);
        QCOMPARE(doc.undoStack()->count(), before + 1);
        QVERIFY(sc::separateColourLinesAsync(doc, ApplyTo::AllDrawings, sc::SeparateOptions(),
            [&](const sc::ScanReport &r) { separated = r.applied && r.done == 3; }));
        QVERIFY(fillops::AsyncQueue::instance().waitIdle());
        QVERIFY(separated);
        QCOMPARE(doc.undoStack()->count(), before + 2);
        QCOMPARE(l->subLayers.size(), 1);
        // A change made while the job runs drops its result.
        doc.undoStack()->undo();
        doc.undoStack()->undo();
        QCOMPARE(l->subLayers.size(), 0);
    }

    // ---- G123 check views ------------------------------------------------------------

    void checkViewsDrawTheirKindOfArt()
    {
        Document doc;
        wptest::useVectorArt(doc);
        const ColorId red = solid(doc, Qt::red) ? solid(doc, Qt::red) : addSwatch(doc, "Red", QColor(220, 30, 30));
        const QColor redColour = doc.scene().palettes.colorOf(red);
        Layer *l = doc.scene().drawingLayers().first();
        doc.setCurrentLayer(l->uid);
        Drawing *d = doc.editableDrawing();
        d->layer(ArtLayer::Colour).fills.push_back(rectFill(QRectF(-300, -150, 200, 200), red));
        d->layer(ArtLayer::Colour).fills.push_back(rectFill(QRectF(100, -150, 200, 200), red));
        VectorStroke line;
        line.uid = newUid();
        line.type = StrokeType::Pencil;
        line.width = 20;
        line.minWidth = 20;
        line.color = addSwatch(doc, "Ink", QColor(40, 40, 200));
        for (QPointF pt : { QPointF(-50, 150), QPointF(50, 150) }) {
            StrokePoint sp;
            sp.pos = pt;
            line.points.push_back(sp);
        }
        d->layer(ArtLayer::Line).strokes.push_back(line);
        doc.notifyLayersChanged();

        CanvasView canvas(&doc);
        canvas.resize(800, 500);
        canvas.resetView();
        const QPointF fillA = canvas.mapToView(QPointF(-200, -50));
        const QPointF fillB = canvas.mapToView(QPointF(200, -50));
        const QPointF lineP = canvas.mapToView(QPointF(0, 150));
        const QPointF empty = canvas.mapToView(QPointF(0, -100));
        auto px = [&](const QImage &img, const QPointF &v) {
            const qreal dpr = img.devicePixelRatio();
            return QColor::fromRgb(img.pixel(int(v.x() * dpr), int(v.y() * dpr)));
        };
        auto setMode = [&](CheckView m) {
            ViewOptions v = doc.viewOptions();
            v.checkView = m;
            doc.setViewOptions(v);
            return canvas.renderDirect();
        };
        const int undoCount = doc.undoStack()->count();
        const quint64 serial = doc.editSerial();

        QImage normal = setMode(CheckView::None);
        QCOMPARE(px(normal, fillA).rgb(), redColour.rgb());
        QCOMPARE(px(normal, lineP).rgb(), QColor(40, 40, 200).rgb());

        QImage ink = setMode(CheckView::Ink);
        QCOMPARE(px(ink, lineP).rgb(), QColor(0, 0, 0).rgb()); // Lines in one colour
        QCOMPARE(px(ink, fillA).rgb(), QColor(Qt::white).rgb()); // Fills are gone

        QImage paint = setMode(CheckView::Paint);
        QCOMPARE(px(paint, fillA).rgb(), redColour.rgb());
        QCOMPARE(px(paint, lineP).rgb(), QColor(Qt::white).rgb()); // Lines are gone

        QImage fill = setMode(CheckView::Fill);
        const QColor fa = px(fill, fillA), fb = px(fill, fillB);
        QVERIFY(fa.rgb() != fb.rgb()); // Distinct flat colours
        QVERIFY(fa.rgb() != redColour.rgb());
        QCOMPARE(fa.rgb(), Renderer::checkFillColour(0, int(ArtLayer::Colour)).rgb());
        QCOMPARE(fb.rgb(), Renderer::checkFillColour(1, int(ArtLayer::Colour)).rgb());
        QCOMPARE(px(fill, lineP).rgb(), QColor(Qt::white).rgb());

        QImage black = setMode(CheckView::BlackBackground);
        QCOMPARE(px(black, empty).rgb(), QColor(Qt::black).rgb());
        QCOMPARE(px(black, fillA).rgb(), redColour.rgb()); // Art is unchanged

        QImage trans = setMode(CheckView::Transparency);
        const QColor t1 = px(trans, empty), t2 = px(trans, empty + QPointF(8, 0));
        QVERIFY(t1.rgb() != t2.rgb()); // A checkerboard
        QVERIFY(t1.red() == t1.green() && t2.red() == t2.green());
        QCOMPARE(px(trans, fillA).rgb(), redColour.rgb());

        // View-only: nothing about the document changed.
        QCOMPARE(doc.undoStack()->count(), undoCount);
        QCOMPARE(doc.editSerial(), serial);
        setMode(CheckView::None);
        QCOMPARE(doc.scene().drawingLayers().first()->drawingAt(0)->layer(ArtLayer::Colour).fills.size(), 2);
    }

    void gapCheckMarksEnclosedUnpaintedAreas()
    {
        Document doc;
        wptest::useVectorArt(doc);
        const ColorId ink = doc.currentColor();
        Layer *l = doc.scene().drawingLayers().first();
        doc.setCurrentLayer(l->uid);
        Drawing *d = doc.editableDrawing();
        // Two closed boxes; the second one is painted.
        d->layer(ArtLayer::Line).strokes.push_back(rectStroke(QRectF(-300, -150, 200, 200), ink));
        d->layer(ArtLayer::Line).strokes.push_back(rectStroke(QRectF(100, -150, 200, 200), ink));
        d->layer(ArtLayer::Colour).fills.push_back(rectFill(QRectF(100, -150, 200, 200), ink));
        // An open stroke.
        VectorStroke open = rectStroke(QRectF(-50, 100, 100, 60), ink);
        open.closed = false;
        d->layer(ArtLayer::Line).strokes.push_back(open);
        doc.notifyLayersChanged();
        CanvasView canvas(&doc);
        canvas.resize(800, 500);
        canvas.resetView();
        ViewOptions v = doc.viewOptions();
        v.checkView = CheckView::Gap;
        doc.setViewOptions(v);
        const QImage img = canvas.renderDirect();
        auto px = [&](const QPointF &stage) {
            const QPointF v2 = canvas.mapToView(stage);
            return QColor::fromRgb(img.pixel(int(v2.x() * img.devicePixelRatio()), int(v2.y() * img.devicePixelRatio())));
        };
        QCOMPARE(px(QPointF(-200, -50)).rgb(), Renderer::checkGapColour().rgb()); // Empty box
        QCOMPARE(px(QPointF(200, -50)).rgb(), ink == 0 ? QColor(Qt::white).rgb() : px(QPointF(200, -50)).rgb());
        QVERIFY(px(QPointF(200, -50)).rgb() != Renderer::checkGapColour().rgb()); // Painted box
        QVERIFY(px(QPointF(0, 130)).rgb() != Renderer::checkGapColour().rgb()); // Open shape
        QCOMPARE(px(QPointF(-400, 0)).rgb(), QColor(Qt::white).rgb()); // Outside
    }

    void gapCheckWorksOnBitmapLayers()
    {
        QImage ring(160, 80, QImage::Format_ARGB32_Premultiplied);
        ring.fill(Qt::transparent);
        QPainter p(&ring);
        p.setCompositionMode(QPainter::CompositionMode_Source);
        p.fillRect(0, 0, 160, 80, Qt::black);
        p.fillRect(10, 10, 140, 60, Qt::transparent);
        p.end();
        QImage gapOnly = ring;
        QImage filled = ring;
        {
            QPainter q(&filled);
            q.setCompositionMode(QPainter::CompositionMode_Source);
            q.fillRect(10, 10, 140, 60, Qt::red);
        }
        QImage img(ring);
        // Detection on the flat image: the enclosed hole is 140 x 60 = 8400 px.
        QCOMPARE(Renderer::markEnclosedGaps(img, false), 140 * 60);
        QCOMPARE(Renderer::markEnclosedGaps(filled, false), 0);
        // Highlight paints exactly those pixels.
        Renderer::markEnclosedGaps(gapOnly, true);
        QCOMPARE(gapOnly.pixelColor(80, 40).rgb(), Renderer::checkGapColour().rgb());
        QCOMPARE(gapOnly.pixelColor(2, 2).rgb(), QColor(Qt::black).rgb());
    }

    void checkViewsKeepCachesExact()
    {
        CanvasView::setCacheVerification(true);
        auto off = qScopeGuard([] { CanvasView::setCacheVerification(false); });
        const int before = CanvasView::cacheMismatches();
        Document doc;
        wptest::useVectorArt(doc);
        const ColorId c = doc.currentColor();
        // Enough held layers for run caches, one with a blend mode and one clipped.
        for (int i = 0; i < 9; ++i) {
            Layer *l = doc.addLayer(LayerType::Drawing);
            doc.setCurrentLayer(l->uid);
            const QString name = doc.createDrawing(l->uid, 0);
            doc.exposeDrawing(l->uid, 0, doc.scene().frameCount - 1, name);
            Drawing *d = l->findDrawing(name);
            d->layer(ArtLayer::Colour).fills.push_back(
                rectFill(QRectF(-400 + i * 60, -150, 120, 200), c));
            d->layer(ArtLayer::Line).strokes.push_back(
                rectStroke(QRectF(-400 + i * 60, -150, 120, 200), c));
            if (i == 4)
                l->blend = BlendMode::Multiply;
            if (i == 6)
                l->clipToBelow = true;
        }
        doc.notifyLayersChanged();
        CanvasView canvas(&doc);
        canvas.resize(800, 500);
        for (CheckView m : { CheckView::None, CheckView::Gap, CheckView::Fill, CheckView::Ink,
                 CheckView::Paint, CheckView::Transparency, CheckView::BlackBackground,
                 CheckView::None }) {
            ViewOptions v = doc.viewOptions();
            v.checkView = m;
            doc.setViewOptions(v);
            for (int f : { 0, 1, 2, 1 }) {
                doc.setCurrentFrame(f);
                (void)canvas.grab();
            }
            doc.setCurrentLayer(doc.scene().drawingLayers()[int(m) % 9]->uid); // Split caches
            (void)canvas.grab();
        }
        QCOMPARE(CanvasView::cacheMismatches(), before);
    }

    void checkViewsNeverBandOrSplit()
    {
        Document doc;
        wptest::useVectorArt(doc);
        Renderer::Options o;
        QVERIFY(Renderer::canRenderInBands(doc.scene(), o));
        o.checkView = CheckView::Gap;
        QVERIFY(!Renderer::canRenderInBands(doc.scene(), o));
    }

    // ---- G124 colour model ------------------------------------------------------------

    void pickingSetsTheNearestSwatchById()
    {
        Document doc;
        const ColorId a = addSwatch(doc, "Skin", QColor(250, 210, 180));
        const ColorId b = addSwatch(doc, "Hair", QColor(60, 40, 30));
        const ColorId c = addSwatch(doc, "Eye", QColor(30, 120, 200));
        QImage model(30, 10, QImage::Format_ARGB32_Premultiplied);
        model.fill(Qt::transparent);
        QPainter p(&model);
        p.fillRect(0, 0, 10, 10, QColor(246, 205, 175)); // Near skin
        p.fillRect(10, 0, 10, 10, QColor(70, 50, 40)); // Near hair
        p.fillRect(20, 0, 10, 10, QColor(30, 120, 200)); // Exactly the eye
        p.end();
        ColourModel m;
        m.image = model;
        m.name = QStringLiteral("sheet");
        doc.setColourModel(m);
        double dist = -1;
        QCOMPARE(colourmodel::pickFromModel(doc, QPointF(5, 5), &dist), a);
        QCOMPARE(doc.currentColor(), a);
        QVERIFY(dist > 0);
        QCOMPARE(colourmodel::pickFromModel(doc, QPointF(15, 5)), b);
        QCOMPARE(doc.currentColor(), b);
        QCOMPARE(colourmodel::pickFromModel(doc, QPointF(25, 5), &dist), c);
        QCOMPARE(dist, 0.0);
        // Outside the sheet or on a transparent pixel: nothing changes.
        QCOMPARE(colourmodel::pickFromModel(doc, QPointF(-3, 5)), ColorId(0));
        QCOMPARE(colourmodel::pickFromModel(doc, QPointF(5, 50)), ColorId(0));
        QCOMPARE(doc.currentColor(), c);
    }

    void colourModelUndoAndProjectRoundTrip()
    {
        Document doc;
        QImage model(8, 8, QImage::Format_ARGB32_Premultiplied);
        model.fill(QColor(10, 200, 90));
        ColourModel m;
        m.image = model;
        m.name = QStringLiteral("hero");
        const int before = doc.undoStack()->count();
        doc.setColourModel(m);
        QCOMPARE(doc.undoStack()->count(), before + 1);
        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("t.wpro"));
        QVERIFY(io::saveScene(doc.scene(), path));
        auto loaded = io::loadScene(path);
        QVERIFY(loaded);
        QCOMPARE(loaded->colourModel.name, QStringLiteral("hero"));
        QCOMPARE(loaded->colourModel.image.size(), QSize(8, 8));
        QCOMPARE(loaded->colourModel.image.pixelColor(3, 3), QColor(10, 200, 90));
        doc.undoStack()->undo();
        QVERIFY(doc.scene().colourModel.isEmpty());
        // A project without a model loads as before.
        QVERIFY(io::saveScene(doc.scene(), path));
        QVERIFY(io::loadScene(path)->colourModel.isEmpty());
    }

    void createsAPaletteFromTheModel()
    {
        Document doc;
        QImage model(60, 20, QImage::Format_ARGB32_Premultiplied);
        model.fill(Qt::transparent);
        QPainter p(&model);
        p.fillRect(0, 0, 30, 20, QColor(200, 30, 30)); // Half the sheet
        p.fillRect(30, 0, 15, 20, QColor(30, 200, 30));
        p.fillRect(45, 0, 15, 20, QColor(30, 30, 200));
        p.end();
        ColourModel m;
        m.image = model;
        doc.setColourModel(m);
        for (auto method : { colourmodel::Method::KMeans, colourmodel::Method::UniqueColours }) {
            const QVector<QColor> cols = colourmodel::extractColours(model, method, 3);
            QCOMPARE(cols.size(), 3);
            QVERIFY(std::abs(cols[0].red() - 200) <= 8 && cols[0].green() < 40); // Most used first
        }
        const int palettes = doc.scene().palettes.palettes.size();
        const int steps = doc.undoStack()->count();
        const Uid uid = colourmodel::createPaletteFromModel(doc, colourmodel::Method::KMeans, 3, "Hero");
        QVERIFY(uid);
        QCOMPARE(doc.scene().palettes.palettes.size(), palettes + 1);
        QCOMPARE(doc.undoStack()->count(), steps + 1);
        QCOMPARE(doc.scene().palettes.findPalette(uid)->swatches.size(), 3);
        // The cap holds.
        QImage noise(100, 100, QImage::Format_ARGB32_Premultiplied);
        for (int y = 0; y < 100; ++y)
            for (int x = 0; x < 100; ++x)
                noise.setPixel(x, y, qRgb(x * 2, y * 2, (x * y) % 256));
        QVERIFY(colourmodel::extractColours(noise, colourmodel::Method::UniqueColours, 5000).size()
            <= colourmodel::kMaxModelColours);
        QVERIFY(colourmodel::extractColours(noise, colourmodel::Method::KMeans, 5000).size()
            <= colourmodel::kMaxModelColours);
        // No model, no palette, no undo entry.
        Document empty;
        const int n = empty.undoStack()->count();
        QCOMPARE(colourmodel::createPaletteFromModel(empty, colourmodel::Method::KMeans, 8, {}), Uid(0));
        QCOMPARE(empty.undoStack()->count(), n);
    }

    // ---- review fixes -----------------------------------------------------------------

    void scanOpsIgnoreLockAlphaAndSelection()
    {
        Document doc;
        QImage scan(60, 20, QImage::Format_ARGB32_Premultiplied);
        scan.fill(qRgb(250, 250, 250));
        QPainter p(&scan);
        p.fillRect(40, 5, 10, 10, QColor(20, 20, 20));
        p.end();
        Layer *l = scanLayer(doc, { scan });
        l->lockAlpha = true;
        QPainterPath sel;
        sel.addRect(QRectF(-30, -10, 10, 20)); // Only the far left strip
        doc.setSelection(SelectionMask::fromPath(sel, false), QStringLiteral("S"));
        const sc::ScanReport r = sc::cleanScans(doc, ApplyTo::Current, sc::CleanOptions());
        QVERIFY2(r.applied, qPrintable(r.message));
        const BitmapCanvas &line = l->drawingAt(0)->layer(ArtLayer::Line).bitmap;
        const double ox = line.origin.x(), oy = line.origin.y();
        QCOMPARE(pixelAtStage(line, ox + 5, oy + 5).alpha(), 0); // Paper gone inside the selection
        QCOMPARE(pixelAtStage(line, ox + 55, oy + 15).alpha(), 0); // And outside it
        QVERIFY(pixelAtStage(line, ox + 45, oy + 10).alpha() >= 230); // The line, outside it
    }

    void cleanKeepsLineArtWhenTheScanIsOnAnotherLayer()
    {
        Document doc;
        QImage scan(60, 20, QImage::Format_ARGB32_Premultiplied);
        scan.fill(qRgb(250, 250, 250));
        QPainter p(&scan);
        p.fillRect(40, 5, 10, 10, QColor(20, 20, 20));
        p.end();
        Layer *l = scanLayer(doc, { scan }, ArtLayer::Colour);
        BitmapCanvas &old = l->drawingAt(0)->layer(ArtLayer::Line).bitmap;
        old.setImage(QImage(60, 20, QImage::Format_ARGB32_Premultiplied));
        old.edit().fill(0);
        old.edit().setPixel(3, 3, qPremultiply(qRgba(200, 0, 0, 255)));
        old.origin = QPointF(-30, -10);
        old.scale = 1.0;
        const sc::ScanReport r = sc::cleanScans(doc, ApplyTo::Current, sc::CleanOptions());
        QVERIFY2(r.applied, qPrintable(r.message));
        const BitmapCanvas &line = l->drawingAt(0)->layer(ArtLayer::Line).bitmap;
        QCOMPARE(pixelAtStage(line, -30 + 3, -10 + 3).rgb(), QColor(200, 0, 0).rgb()); // Kept
        QVERIFY(pixelAtStage(line, -30 + 45, -10 + 10).alpha() >= 230); // Cleaned scan added
    }

    void separatingAgainWithoutColourClearsTheOldTrace()
    {
        Document doc;
        QImage scan(40, 20, QImage::Format_ARGB32_Premultiplied);
        scan.fill(qRgb(250, 250, 250));
        QPainter p(&scan);
        p.fillRect(5, 5, 10, 10, QColor(230, 40, 40));
        p.end();
        Layer *l = scanLayer(doc, { scan });
        sc::ScanReport r = sc::separateColourLinesInDocument(doc, ApplyTo::Current, sc::SeparateOptions());
        QVERIFY2(r.applied, qPrintable(r.message));
        QCOMPARE(r.primary, 100);
        Uid sub = 0;
        for (const SubLayerDef &d : l->subLayers)
            if (d.role == SubLayerDef::Role::ColourTrace)
                sub = d.uid;
        QVERIFY(sub);
        QVERIFY(!l->drawingAt(0)->subArt.at(sub).bitmap.isNull());
        // The scan is still on the Line layer; the red lines were taken out of it, so
        // put the scan back and separate with the red rule off.
        l->drawingAt(0)->layer(ArtLayer::Line).bitmap.setImage(scan);
        sc::SeparateOptions o;
        o.red.enabled = false;
        r = sc::separateColourLinesInDocument(doc, ApplyTo::Current, o);
        QVERIFY2(r.applied, qPrintable(r.message));
        QCOMPARE(r.primary, 0);
        const auto it = l->drawingAt(0)->subArt.find(sub);
        QVERIFY(it == l->drawingAt(0)->subArt.end() || it->second.bitmap.isNull());
    }

    void inkViewDropsStrokesOfPaintArtLayers()
    {
        Document doc;
        wptest::useVectorArt(doc);
        Layer *l = doc.scene().drawingLayers().first();
        doc.setCurrentLayer(l->uid);
        Drawing *d = doc.editableDrawing();
        VectorStroke line;
        line.uid = newUid();
        line.type = StrokeType::Pencil;
        line.width = 20;
        line.minWidth = 20;
        line.color = addSwatch(doc, "Ink", QColor(40, 40, 200));
        for (QPointF pt : { QPointF(-50, 0), QPointF(50, 0) }) {
            StrokePoint sp;
            sp.pos = pt;
            line.points.push_back(sp);
        }
        d->layer(ArtLayer::Colour).strokes.push_back(line); // A paint-layer stroke
        doc.notifyLayersChanged();
        CanvasView canvas(&doc);
        canvas.resize(800, 500);
        canvas.resetView();
        const QPointF at = canvas.mapToView(QPointF(0, 0));
        auto px = [&](const QImage &img) {
            const qreal dpr = img.devicePixelRatio();
            return QColor::fromRgb(img.pixel(int(at.x() * dpr), int(at.y() * dpr)));
        };
        ViewOptions v = doc.viewOptions();
        v.checkView = CheckView::None;
        doc.setViewOptions(v);
        QCOMPARE(px(canvas.renderDirect()).rgb(), QColor(40, 40, 200).rgb());
        v.checkView = CheckView::Ink;
        doc.setViewOptions(v);
        QCOMPARE(px(canvas.renderDirect()).rgb(), QColor(Qt::white).rgb());
        v.checkView = CheckView::Paint;
        doc.setViewOptions(v);
        QCOMPARE(px(canvas.renderDirect()).rgb(), QColor(Qt::white).rgb());
    }

    void colourModelSamplingReachesEveryColumn()
    {
        // 2000x1000: a linear stride of 50 would only ever visit columns 0, 50, 100 ...
        QImage sheet(2000, 1000, QImage::Format_ARGB32_Premultiplied);
        sheet.fill(QColor(200, 30, 30));
        QPainter p(&sheet);
        p.fillRect(60, 0, 30, 1000, QColor(30, 30, 200)); // A chip between those columns
        p.end();
        const QVector<QColor> cols
            = colourmodel::extractColours(sheet, colourmodel::Method::UniqueColours, 4);
        bool blue = false;
        for (const QColor &c : cols)
            blue |= c.blue() > 150 && c.red() < 80;
        QVERIFY(blue);
    }

    void detachedDrawingPathsKeepTheirShape()
    {
        Drawing d;
        FillRegion f = rectFill(QRectF(-10, -20, 30, 40), 1);
        f.path.lineTo(5, 5);
        f.path.cubicTo(1, 2, 3, 4, 7, 8);
        const QPainterPath before = f.path;
        d.layer(ArtLayer::Colour).fills.push_back(f);
        d.subArt[7].fills.push_back(f);
        fillops::detachDrawingPaths(d);
        QCOMPARE(d.layer(ArtLayer::Colour).fills[0].path.elementCount(), before.elementCount());
        QCOMPARE(d.layer(ArtLayer::Colour).fills[0].path.boundingRect(), before.boundingRect());
        QCOMPARE(d.subArt[7].fills[0].path.elementCount(), before.elementCount());
    }

    // ---- G127 auto-colour --------------------------------------------------------------

    void autoColoursVectorInbetweens()
    {
        Document doc;
        wptest::useVectorArt(doc);
        const ColorId lineC = doc.currentColor();
        const ColorId skin = addSwatch(doc, "Skin", QColor(250, 210, 180));
        const ColorId blue = addSwatch(doc, "Blue", QColor(30, 60, 200));
        Layer *l = doc.scene().drawingLayers().first();
        doc.setCurrentLayer(l->uid);
        const QString k1 = doc.createDrawing(l->uid, 0);
        const QString ib = doc.createDrawing(l->uid, 1);
        const QString k2 = doc.createDrawing(l->uid, 2);
        doc.setDrawingMark(l->uid, k1, DrawingMark::Key);
        doc.setDrawingMark(l->uid, ib, DrawingMark::InBetween);
        doc.setDrawingMark(l->uid, k2, DrawingMark::Key);
        const QRectF box(-200, -100, 160, 160); // Painted in both keys
        const QRectF box2(80, -100, 120, 160); // Painted nowhere
        for (const QString &n : { k1, ib, k2 }) {
            Drawing *d = l->findDrawing(n);
            d->layer(ArtLayer::Line).strokes.push_back(rectStroke(box, lineC));
            d->layer(ArtLayer::Line).strokes.push_back(rectStroke(box2, lineC));
        }
        l->findDrawing(k1)->layer(ArtLayer::Colour).fills.push_back(rectFill(box, skin));
        l->findDrawing(k2)->layer(ArtLayer::Colour).fills.push_back(rectFill(box, blue));
        // An open shape in the in-between is never filled.
        VectorStroke open = rectStroke(QRectF(-100, 120, 100, 50), lineC);
        open.closed = false;
        l->findDrawing(ib)->layer(ArtLayer::Line).strokes.push_back(open);
        l->findDrawing(k1)->layer(ArtLayer::Colour).fills.push_back(rectFill(QRectF(-100, 120, 100, 50), skin));
        doc.setCurrentFrame(1);
        doc.notifyLayersChanged();

        QString prev, next;
        QVERIFY(autocolour::inbetweenKeys(*l, ib, &prev, &next));
        QCOMPARE(prev, k1);
        QCOMPARE(next, k2);
        QVERIFY(!autocolour::inbetweenKeys(*l, k1, nullptr, nullptr));

        const int before = doc.undoStack()->count();
        const autocolour::Report r = autocolour::autoColour(doc, ApplyTo::AllDrawings);
        QVERIFY2(r.applied, qPrintable(r.message));
        QCOMPARE(r.filled, 1);
        QCOMPARE(r.left, 1); // box2: no paint in the keys
        QCOMPARE(r.drawings, 1);
        QCOMPARE(doc.undoStack()->count(), before + 1);
        const ArtContent &col = l->findDrawing(ib)->layer(ArtLayer::Colour);
        QCOMPARE(col.fills.size(), 1);
        QCOMPARE(col.fills[0].color, skin); // Nearest key (the previous one on a tie)
        QVERIFY(col.fills[0].path.contains(QPointF(-120, -20)));
        QVERIFY(!col.fills[0].path.contains(QPointF(140, -20)));
        // Keys are untouched.
        QCOMPARE(l->findDrawing(k1)->layer(ArtLayer::Colour).fills.size(), 2);
        doc.undoStack()->undo();
        QCOMPARE(l->findDrawing(ib)->layer(ArtLayer::Colour).fills.size(), 0);
        // Already painted: a second run does nothing and records nothing.
        doc.undoStack()->redo();
        const int steps = doc.undoStack()->count();
        const autocolour::Report again = autocolour::autoColour(doc, ApplyTo::AllDrawings);
        QVERIFY(!again.applied);
        QCOMPARE(doc.undoStack()->count(), steps);
    }

    void autoColoursBitmapInbetweensFromTheNearerKey()
    {
        Document doc;
        Layer *l = doc.addLayer(LayerType::Drawing);
        doc.setCurrentLayer(l->uid);
        doc.setCurrentArtLayer(ArtLayer::Line);
        QVector<QString> names;
        for (int i = 0; i < 4; ++i)
            names << doc.createDrawing(l->uid, i);
        doc.setDrawingMark(l->uid, names[0], DrawingMark::Key);
        doc.setDrawingMark(l->uid, names[3], DrawingMark::Key);
        // names[1], names[2]: unmarked, between two keys = in-betweens.
        auto ring = [](bool paintIn, const QColor &paint) {
            QImage line(120, 80, QImage::Format_ARGB32_Premultiplied);
            line.fill(Qt::transparent);
            QPainter p(&line);
            p.setPen(QPen(Qt::black, 4));
            p.drawRect(QRect(20, 15, 80, 50));
            p.end();
            QImage col(120, 80, QImage::Format_ARGB32_Premultiplied);
            col.fill(Qt::transparent);
            if (paintIn) {
                QPainter q(&col);
                q.fillRect(QRect(20, 15, 80, 50), paint);
            }
            return std::pair<QImage, QImage>(line, col);
        };
        const QColor skin(250, 210, 180), blue(30, 60, 200);
        for (int i = 0; i < 4; ++i) {
            const auto imgs = ring(i == 0 || i == 3, i == 0 ? skin : blue);
            Drawing *d = l->findDrawing(names[i]);
            for (ArtLayer a : { ArtLayer::Line, ArtLayer::Colour }) {
                BitmapCanvas &b = d->layer(a).bitmap;
                b.setImage(a == ArtLayer::Line ? imgs.first : imgs.second);
                b.origin = QPointF(-60, -40);
                b.scale = 1;
            }
        }
        doc.notifyLayersChanged();
        doc.setCurrentFrame(1);
        const int before = doc.undoStack()->count();
        const autocolour::Report r = autocolour::autoColour(doc, ApplyTo::AllDrawings);
        QVERIFY2(r.applied, qPrintable(r.message));
        QCOMPARE(r.filled, 2);
        QCOMPARE(r.left, 0);
        QCOMPARE(doc.undoStack()->count(), before + 1);
        auto colourAt = [&](int drawing, double x, double y) {
            return pixelAtStage(l->findDrawing(names[drawing])->layer(ArtLayer::Colour).bitmap, x, y);
        };
        // Drawing 2 is nearer the first key, drawing 3 (index 2) the last... the
        // distance counts drawings: 1 is 1 from key 0, 2 is 1 from key 3.
        QCOMPARE(colourAt(1, 0, 0).rgb(), skin.rgb());
        QCOMPARE(colourAt(2, 0, 0).rgb(), blue.rgb());
        QCOMPARE(colourAt(1, 0, 0).alpha(), 255);
        // Outside the box stays clear; the paint tucks under the 4 px line.
        QCOMPARE(colourAt(1, -55, 0).alpha(), 0);
        QCOMPARE(colourAt(1, 0, -38).alpha(), 0);
        QVERIFY(colourAt(1, -39, 0).alpha() == 255); // Under the line's inner edge
        QCOMPARE(r.notes.size(), 2);
    }

    void autoColourOnlyWhereTheKeyHadPaint()
    {
        Document doc;
        wptest::useVectorArt(doc);
        const ColorId lineC = doc.currentColor();
        Layer *l = doc.scene().drawingLayers().first();
        doc.setCurrentLayer(l->uid);
        const QString k1 = doc.createDrawing(l->uid, 0);
        const QString ib = doc.createDrawing(l->uid, 1);
        doc.setDrawingMark(l->uid, k1, DrawingMark::Key);
        doc.setDrawingMark(l->uid, ib, DrawingMark::InBetween);
        for (const QString &n : { k1, ib })
            l->findDrawing(n)->layer(ArtLayer::Line).strokes.push_back(
                rectStroke(QRectF(-100, -100, 200, 200), lineC));
        doc.notifyLayersChanged();
        const int steps = doc.undoStack()->count();
        const autocolour::Report r = autocolour::autoColour(doc, ApplyTo::AllDrawings);
        QVERIFY(!r.applied); // Nothing to copy: no paint in the key
        QCOMPARE(r.left, 1);
        QCOMPARE(doc.undoStack()->count(), steps);
        QCOMPARE(l->findDrawing(ib)->layer(ArtLayer::Colour).fills.size(), 0);
    }
};

QTEST_MAIN(TestScanCheck)
#include "tst_scan_check.moc"
