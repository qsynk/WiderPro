#include "core/Document.h"
#include "panels/colour/ArtColours.h"
#include "panels/colour/ColourOps.h"
#include "panels/colour/ReplaceColourCard.h"
#include "panels/colour/ColourPanel.h"
#include "panels/colour/SwatchCard.h"
#include "widgets/colour/ColourWheel.h"
#include "widgets/colour/ColourWidgets.h"
#include "widgets/colour/PaletteView.h"

#include <QApplication>
#include <QKeyEvent>
#include <QSignalSpy>
#include <QLineEdit>
#include <QTemporaryDir>
#include <QTest>

using namespace wp;
using namespace wp::colourops;

namespace {

VectorStroke strokeWith(ColorId c)
{
    VectorStroke s;
    s.uid = newUid();
    s.color = c;
    StrokePoint a, b;
    a.pos = { 0, 0 };
    b.pos = { 10, 10 };
    s.points = { a, b };
    return s;
}

} // namespace

class TestColour : public QObject {
    Q_OBJECT

private slots:
    void swatchOperations()
    {
        Document doc;
        const Uid pal = doc.scene().palettes.palettes.first().uid;
        const int base = doc.scene().palettes.palettes.first().swatches.size();
        const ColorId id = addSwatch(&doc, pal, QStringLiteral("Mine"), QColor(10, 20, 30));
        QVERIFY(id);
        QCOMPARE(doc.scene().palettes.colorOf(id), QColor(10, 20, 30));
        QVERIFY(renameSwatch(&doc, pal, id, QStringLiteral("Renamed")));
        QCOMPARE(doc.scene().palettes.resolve(id)->name, QStringLiteral("Renamed"));
        QVERIFY(setSwatchProtected(&doc, pal, id, true));
        QVERIFY(doc.scene().palettes.isProtected(id));
        const ColorId dup = duplicateSwatch(&doc, pal, id);
        QVERIFY(dup && dup != id);
        QCOMPARE(doc.scene().palettes.findPalette(pal)->swatches.size(), base + 2);
        QVERIFY(moveSwatch(&doc, pal, doc.scene().palettes.findPalette(pal)->indexOf(dup), 0));
        QCOMPARE(doc.scene().palettes.findPalette(pal)->swatches.first().id, dup);
        QVERIFY(deleteSwatch(&doc, pal, id));
        QVERIFY(!doc.scene().palettes.resolve(id));
        doc.undoStack()->undo();
        QVERIFY(doc.scene().palettes.resolve(id));
        doc.undoStack()->undo(); // move
        doc.undoStack()->undo(); // duplicate
        doc.undoStack()->undo(); // protect
        QVERIFY(!doc.scene().palettes.isProtected(id));
    }

    void cloneKeepsIdsAndPriority()
    {
        Document doc;
        const Palette orig = doc.scene().palettes.palettes.first();
        const Uid cl = clonePalette(&doc, orig.uid, QStringLiteral("Night"));
        QVERIFY(cl);
        const PaletteList &pl = doc.scene().palettes;
        QCOMPARE(pl.palettes.size(), 2);
        QCOMPARE(pl.palettes.first().uid, cl); // Clone has priority
        const ColorId id = orig.swatches.first().id;
        QVERIFY(pl.findPalette(cl)->find(id));
        // Recolour the clone's swatch: the clone (top) wins.
        Swatch look = *pl.findPalette(cl)->find(id);
        look.color = QColor(1, 2, 3);
        QVERIFY(setSwatchLook(&doc, cl, look, {}));
        QCOMPARE(doc.scene().palettes.colorOf(id), QColor(1, 2, 3));
        // Move the clone down: the original wins again.
        QVERIFY(movePalette(&doc, cl, 1));
        QCOMPARE(doc.scene().palettes.colorOf(id), orig.swatches.first().color);
        // Duplicate gets new ids.
        const Uid dup = duplicatePalette(&doc, orig.uid);
        QVERIFY(dup);
        QVERIFY(!doc.scene().palettes.findPalette(dup)->find(id));
        QCOMPARE(doc.scene().palettes.findPalette(dup)->swatches.size(), orig.swatches.size());
    }

    void paletteDeleteRenameAndRefuseLast()
    {
        Document doc;
        const Uid first = doc.scene().palettes.palettes.first().uid;
        QVERIFY(!deletePalette(&doc, first)); // last palette
        const Uid second = addPalette(&doc, QStringLiteral("Second"));
        QVERIFY(second);
        QVERIFY(renamePalette(&doc, second, QStringLiteral("Renamed")));
        QCOMPARE(doc.scene().palettes.findPalette(second)->name, QStringLiteral("Renamed"));
        QVERIFY(deletePalette(&doc, second));
        QVERIFY(!doc.scene().palettes.findPalette(second));
        doc.undoStack()->undo();
        QVERIFY(doc.scene().palettes.findPalette(second));
    }

    void cardEditsAreOneStepPerDrag()
    {
        Document doc;
        AppContext ctx;
        ctx.doc = &doc;
        ColourPanel panel(ctx);
        panel.resize(262, 700);
        panel.show();
        const Palette &p = doc.scene().palettes.palettes.first();
        const ColorId id = p.swatches.at(5).id;
        const QColor was = p.swatches.at(5).color;
        panel.openSwatchCard(p.uid, id);
        SwatchCard *card = panel.swatchCard();
        QVERIFY(card);
        QCOMPARE(card->colourId(), id);
        QCOMPARE(doc.currentColor(), id);
        const int before = doc.undoStack()->count();
        card->setColour(QColor(10, 20, 30));
        card->setColour(QColor(40, 50, 60));
        card->setColour(QColor(70, 80, 90));
        emit card->wheel()->released();
        QCOMPARE(doc.undoStack()->count(), before + 1);
        QCOMPARE(doc.scene().palettes.colorOf(id), QColor(70, 80, 90));
        card->setColour(QColor(1, 2, 3, 128));
        emit card->wheel()->released();
        QCOMPARE(doc.undoStack()->count(), before + 2);
        doc.undoStack()->undo();
        doc.undoStack()->undo();
        QCOMPARE(doc.scene().palettes.colorOf(id), was);
        card->setName(QStringLiteral("Hair"));
        QCOMPARE(doc.scene().palettes.resolve(id)->name, QStringLiteral("Hair"));
        card->setProtectedColour(true);
        QVERIFY(doc.scene().palettes.isProtected(id));
        card->remove();
        QVERIFY(!doc.scene().palettes.resolve(id));
    }

    void cardGradient()
    {
        Document doc;
        AppContext ctx;
        ctx.doc = &doc;
        ColourPanel panel(ctx);
        panel.resize(262, 700);
        panel.show();
        const Palette &p = doc.scene().palettes.palettes.first();
        const ColorId id = p.swatches.first().id;
        panel.openSwatchCard(p.uid, id);
        SwatchCard *card = panel.swatchCard();
        QVERIFY(card);
        card->setType(Swatch::Type::LinearGradient);
        QCOMPARE(doc.scene().palettes.resolve(id)->type, Swatch::Type::LinearGradient);
        QCOMPARE(doc.scene().palettes.resolve(id)->stops.size(), 2);
        card->gradient()->addStopAt(0.5);
        QCOMPARE(doc.scene().palettes.resolve(id)->stops.size(), 3);
        card->gradient()->setSelected(1);
        card->setColour(QColor(255, 0, 0));
        QCOMPARE(doc.scene().palettes.resolve(id)->stops[1].second, QColor(255, 0, 0));
        card->setAngle(45);
        QCOMPARE(doc.scene().palettes.resolve(id)->gradientAngle, 45.0);
        card->setType(Swatch::Type::Solid);
        QCOMPARE(doc.scene().palettes.resolve(id)->type, Swatch::Type::Solid);
    }

    void cardSaysWhereAColourIsUsed()
    {
        Document doc;
        Layer *l = doc.currentLayer();
        const Palette &p = doc.scene().palettes.palettes.first();
        const ColorId id = p.swatches.at(3).id;
        Drawing d = l->drawings.at(doc.createDrawing(l->uid, 0));
        d.layer(ArtLayer::Line).strokes.push_back(strokeWith(id));
        d.layer(ArtLayer::Line).strokes.push_back(strokeWith(id));
        doc.setDrawing(l->uid, d, QStringLiteral("test"));
        SwatchCard card(&doc, p.uid, id);
        QCOMPARE(card.useText(), QStringLiteral("Used by 2 lines and fills in 1 drawings."));
    }

    void clickDrawsWithTheColour()
    {
        Document doc;
        AppContext ctx;
        ctx.doc = &doc;
        ColourPanel panel(ctx);
        panel.resize(262, 700);
        panel.show();
        const Palette &p = doc.scene().palettes.palettes.first();
        const ColorId id = p.swatches.at(7).id;
        const QRect r = panel.view()->swatchRect(p.uid, id);
        QVERIFY(!r.isEmpty());
        QTest::mouseClick(panel.view(), Qt::LeftButton, {}, r.center());
        QCOMPARE(doc.currentColor(), id);
        // "+" keeps the colour in that palette.
        const int n = p.swatches.size();
        QTest::mouseClick(panel.view(), Qt::LeftButton, {}, panel.view()->plusRect(p.uid).center());
        QCOMPARE(doc.scene().palettes.palettes.first().swatches.size(), n + 1);
    }

    void freeColourCanBeKept()
    {
        Document doc;
        AppContext ctx;
        ctx.doc = &doc;
        ColourPanel panel(ctx);
        doc.setCurrentColor(freeColor(QColor(12, 34, 56)));
        const int n = doc.scene().palettes.palettes.first().swatches.size();
        QVERIFY(panel.keepCurrentColour());
        const Palette &p = doc.scene().palettes.palettes.first();
        QCOMPARE(p.swatches.size(), n + 1);
        QCOMPARE(p.swatches.last().color, QColor(12, 34, 56));
        QCOMPARE(doc.currentColor(), p.swatches.last().id);
        QVERIFY(!panel.keepCurrentColour()); // It is a palette colour now
    }

    void draggingMovesColoursBetweenPalettes()
    {
        Document doc;
        AppContext ctx;
        ctx.doc = &doc;
        ColourPanel panel(ctx);
        panel.resize(262, 900);
        panel.show();
        const Uid first = doc.scene().palettes.palettes.first().uid;
        panel.newPalette();
        const Uid second = panel.currentPalette();
        const ColorId id = doc.scene().palettes.findPalette(first)->swatches.at(2).id;
        PaletteView *view = panel.view();
        const QPoint from = view->swatchRect(first, id).center();
        const QPoint to = view->headerRect(second).center();
        const int steps = doc.undoStack()->count();
        QTest::mousePress(view, Qt::LeftButton, {}, from);
        QMouseEvent move(QEvent::MouseMove, to, view->mapToGlobal(to), Qt::NoButton, Qt::LeftButton, {});
        QApplication::sendEvent(view, &move);
        QTest::mouseRelease(view, Qt::LeftButton, {}, to);
        QVERIFY(!doc.scene().palettes.findPalette(first)->find(id));
        QVERIFY(doc.scene().palettes.findPalette(second)->find(id));
        QCOMPARE(doc.undoStack()->count(), steps + 1);
        doc.undoStack()->undo();
        QVERIFY(doc.scene().palettes.findPalette(first)->find(id));
    }

    void movingWithinAPalette()
    {
        Document doc;
        const Palette orig = doc.scene().palettes.palettes.first();
        const ColorId a = orig.swatches[0].id, b = orig.swatches[1].id, c = orig.swatches[2].id;
        QVERIFY(moveColours(&doc, orig.uid, { a }, orig.uid, 3));
        const Palette &p = doc.scene().palettes.palettes.first();
        QCOMPARE(p.swatches[0].id, b);
        QCOMPARE(p.swatches[1].id, c);
        QCOMPARE(p.swatches[2].id, a);
        QVERIFY(!moveColours(&doc, orig.uid, { a }, orig.uid, 3)); // Already there
    }

    void sorting()
    {
        Document doc;
        const Uid pal = doc.scene().palettes.palettes.first().uid;
        QVERIFY(sortPalette(&doc, pal, SortBy::Lightness));
        const Palette *p = doc.scene().palettes.findPalette(pal);
        for (int i = 1; i < p->swatches.size(); ++i)
            QVERIFY(p->swatches[i - 1].color.lightness() <= p->swatches[i].color.lightness());
        QVERIFY(!sortPalette(&doc, pal, SortBy::Lightness));
        QVERIFY(sortPalette(&doc, pal, SortBy::Name));
        p = doc.scene().palettes.findPalette(pal);
        QVERIFY(p->swatches.first().name.localeAwareCompare(p->swatches.last().name) < 0);
        Layer *l = doc.currentLayer();
        const ColorId used = p->swatches.last().id;
        Drawing d = l->drawings.at(doc.createDrawing(l->uid, 0));
        d.layer(ArtLayer::Line).strokes.push_back(strokeWith(used));
        doc.setDrawing(l->uid, d, QStringLiteral("test"));
        QVERIFY(sortPalette(&doc, pal, SortBy::Use));
        QCOMPARE(doc.scene().palettes.findPalette(pal)->swatches.first().id, used);
    }

    void searchRowsAndALargePalette()
    {
        Document doc;
        const Uid pal = doc.scene().palettes.palettes.first().uid;
        doc.modifyPalettes(QStringLiteral("many"), [&](PaletteList &l) {
            for (int i = 0; i < 1000; ++i)
                l.palettes.first().addSolid(QStringLiteral("Many %1").arg(i), QColor::fromHsv(i % 360, 200, 200));
        });
        AppContext ctx;
        ctx.doc = &doc;
        ColourPanel panel(ctx);
        panel.resize(262, 700);
        panel.show();
        PaletteView *view = panel.view();
        QCOMPARE(view->visibleCount(pal), 1020);
        QVERIFY(view->height() > 1000);
        QVERIFY(view->width() <= 262);
        view->setFilter(QStringLiteral("skin"));
        QCOMPARE(view->visibleCount(pal), 3);
        view->setFilter(QString());
        panel.setRows(true);
        const ColorId id = doc.scene().palettes.palettes.first().swatches.at(500).id;
        QVERIFY(view->swatchRect(pal, id).width() > 200);
        panel.setRows(false);
        QVERIFY(view->swatchRect(pal, id).width() < 40);
    }

    void tint()
    {
        Document doc;
        const Uid pal = doc.scene().palettes.palettes.first().uid;
        const Palette &p = doc.scene().palettes.palettes.first();
        const ColorId a = p.swatches.at(0).id, b = p.swatches.at(1).id;
        const QColor bBefore = p.swatches.at(1).color;
        TintParams t;
        t.tint = QColor(0, 0, 255);
        t.amount = 100;
        QCOMPARE(applyTint(&doc, pal, { a }, t), 1);
        QCOMPARE(doc.scene().palettes.colorOf(a), QColor(0, 0, 255));
        QCOMPARE(doc.scene().palettes.colorOf(b), bBefore);
        doc.undoStack()->undo();
        QCOMPARE(doc.scene().palettes.colorOf(a), QColor(Qt::black));
        // Whole palette, alpha preserved
        const int n = doc.scene().palettes.palettes.first().swatches.size();
        QCOMPARE(applyTint(&doc, pal, {}, t), n);
        QCOMPARE(doc.scene().palettes.colorOf(b), QColor(0, 0, 255));
        const ColorId shadow = doc.scene().palettes.palettes.first().swatches.at(18).id;
        QCOMPARE(doc.scene().palettes.colorOf(shadow).alpha(), 0x80);
        // Hue shift
        TintParams h;
        h.hueShift = 120;
        const QColor red(255, 0, 0);
        QCOMPARE(tintColor(red, h).rgb(), QColor(0, 255, 0).rgb());
        QVERIFY(tintColor(red, TintParams {}) == red);
    }

    void recolourAllDrawings()
    {
        Document doc;
        Layer *l = doc.currentLayer();
        QVERIFY(l);
        const Palette &p = doc.scene().palettes.palettes.first();
        const ColorId from = p.swatches.at(5).id, to = p.swatches.at(8).id;
        const QString name = doc.createDrawing(l->uid, 0);
        Drawing d = l->drawings.at(name);
        d.layer(ArtLayer::Line).strokes.push_back(strokeWith(from));
        d.layer(ArtLayer::Line).strokes.push_back(strokeWith(to));
        FillRegion f;
        f.uid = newUid();
        f.color = from;
        d.layer(ArtLayer::Colour).fills.push_back(f);
        doc.setDrawing(l->uid, d, QStringLiteral("test"));
        const int steps = doc.undoStack()->count();
        QCOMPARE(recolourDrawings(&doc, from, to, false), 1);
        QCOMPARE(doc.undoStack()->count(), steps + 1); // one macro
        const Drawing &after = l->drawings.at(name);
        QCOMPARE(after.layer(ArtLayer::Line).strokes[0].color, to);
        QCOMPARE(after.layer(ArtLayer::Colour).fills[0].color, to);
        QCOMPARE(recolourDrawings(&doc, from, to, true), 0); // nothing left
        doc.undoStack()->undo();
        QCOMPARE(l->drawings.at(name).layer(ArtLayer::Line).strokes[0].color, from);
    }

    void importExportRoundTrip()
    {
        Document doc;
        const Palette orig = doc.scene().palettes.palettes.first();
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.filePath(QStringLiteral("p.wppl"));
        QString err;
        QVERIFY2(exportPalette(&doc, orig.uid, path, &err), qPrintable(err));
        const Uid imp = importPalette(&doc, path, &err);
        QVERIFY2(imp, qPrintable(err));
        const Palette *q = doc.scene().palettes.findPalette(imp);
        QVERIFY(q);
        QVERIFY(imp != orig.uid);
        QCOMPARE(q->swatches.size(), orig.swatches.size());
        for (int i = 0; i < orig.swatches.size(); ++i) {
            QCOMPARE(q->swatches[i].id, orig.swatches[i].id);
            QCOMPARE(q->swatches[i].color, orig.swatches[i].color);
            QCOMPARE(q->swatches[i].name, orig.swatches[i].name);
        }
        QVERIFY(!importPalette(&doc, dir.filePath(QStringLiteral("missing.wppl")), &err));
    }

    void replaceInVectorAndPaintedArt()
    {
        Document doc;
        Layer *l = doc.currentLayer();
        const Palette &p = doc.scene().palettes.palettes.first();
        const ColorId from = p.swatches.at(5).id, to = p.swatches.at(8).id;
        const QColor red = p.swatches.at(5).color, green = p.swatches.at(8).color;
        const QString name = doc.createDrawing(l->uid, 0);
        Drawing d = l->drawings.at(name);
        d.layer(ArtLayer::Line).strokes.push_back(strokeWith(from));
        QImage img(10, 10, QImage::Format_ARGB32_Premultiplied);
        img.fill(Qt::transparent);
        img.setPixelColor(1, 1, red);
        QColor half = red;
        half.setAlpha(128);
        img.setPixelColor(2, 2, half);
        img.setPixelColor(3, 3, Qt::blue);
        d.layer(ArtLayer::Colour).bitmap.setImage(img);
        doc.setDrawing(l->uid, d, QStringLiteral("test"));

        ReplaceColourCard card(&doc, from);
        card.setTo(to);
        card.setScope(Scope::Drawing);
        const Hits &found = card.countNow();
        QCOMPARE(found.objects, 1);
        QCOMPARE(found.pixels, qint64(2));
        const int steps = doc.undoStack()->count();
        QCOMPARE(card.apply().drawings, 1);
        QCOMPARE(doc.undoStack()->count(), steps + 1);
        const Drawing &after = l->drawings.at(name);
        QCOMPARE(after.layer(ArtLayer::Line).strokes[0].color, to);
        const QImage &out = after.layer(ArtLayer::Colour).bitmap.image();
        QCOMPARE(out.pixelColor(1, 1).rgb(), green.rgb());
        QCOMPARE(out.pixelColor(2, 2).alpha(), 128);
        QCOMPARE(out.pixelColor(3, 3), QColor(Qt::blue));
        QCOMPARE(card.countNow().pixels, qint64(0));
        doc.undoStack()->undo();
        QCOMPARE(l->drawings.at(name).layer(ArtLayer::Colour).bitmap.image().pixelColor(1, 1), red);
    }

    void linkUnlinkAndCollect()
    {
        Document doc;
        Layer *l = doc.currentLayer();
        const Palette &p = doc.scene().palettes.palettes.first();
        const ColorId red = p.swatches.at(5).id;
        const ColorId looksRed = freeColor(p.swatches.at(5).color);
        const ColorId odd = freeColor(QColor(1, 120, 200));
        const QString name = doc.createDrawing(l->uid, 0);
        Drawing d = l->drawings.at(name);
        d.layer(ArtLayer::Line).strokes.push_back(strokeWith(looksRed));
        d.layer(ArtLayer::Line).strokes.push_back(strokeWith(odd));
        QImage img(20, 20, QImage::Format_ARGB32_Premultiplied);
        img.fill(QColor(90, 40, 10));
        d.layer(ArtLayer::Colour).bitmap.setImage(img);
        doc.setDrawing(l->uid, d, QStringLiteral("test"));
        auto line = [&](int i) { return l->drawings.at(name).layer(ArtLayer::Line).strokes[i].color; };

        QCOMPARE(linkColours(&doc), 1);
        QCOMPARE(line(0), red);
        QCOMPARE(unlinkColours(&doc), 1);
        QCOMPARE(line(0), looksRed);

        const QVector<QColor> found = collectColours(doc, Scope::Layer);
        QCOMPARE(found, QVector<QColor>({ QColor(1, 120, 200), QColor(90, 40, 10) }));
        const Uid made = collectIntoPalette(&doc, Scope::Layer);
        QVERIFY(made);
        QCOMPARE(doc.scene().palettes.findPalette(made)->swatches.size(), 2);
        QVERIFY(collectColours(doc, Scope::Layer).isEmpty());
    }

    void deletingAUsedColourKeepsTheLook()
    {
        Document doc;
        Layer *l = doc.currentLayer();
        const Palette &p = doc.scene().palettes.palettes.first();
        const Uid pal = p.uid;
        const ColorId red = p.swatches.at(5).id;
        const QColor look = p.swatches.at(5).color;
        const QString name = doc.createDrawing(l->uid, 0);
        Drawing d = l->drawings.at(name);
        d.layer(ArtLayer::Line).strokes.push_back(strokeWith(red));
        doc.setDrawing(l->uid, d, QStringLiteral("test"));
        doc.setCurrentColor(red);
        const int steps = doc.undoStack()->count();
        QCOMPARE(removeColours(&doc, pal, { red }), 1);
        const ColorId now = l->drawings.at(name).layer(ArtLayer::Line).strokes[0].color;
        QVERIFY(isFreeColor(now));
        QCOMPARE(doc.scene().palettes.colorOf(now), look);
        QCOMPARE(doc.currentColor(), now);
        QCOMPARE(doc.undoStack()->count(), steps + 1);
        doc.undoStack()->undo();
        QCOMPARE(l->drawings.at(name).layer(ArtLayer::Line).strokes[0].color, red);
    }

    void replaceCardFollowsTheDocument()
    {
        Document doc;
        Layer *l = doc.currentLayer();
        const Uid pal = doc.scene().palettes.palettes.first().uid;
        const ColorId red = doc.scene().palettes.palettes.first().swatches.at(5).id;
        const QString name = doc.createDrawing(l->uid, 0);
        Drawing d = l->drawings.at(name);
        d.layer(ArtLayer::Line).strokes.push_back(strokeWith(red));
        doc.setDrawing(l->uid, d, QStringLiteral("test"));

        ReplaceColourCard card(&doc, red);
        const ColorId added = addSwatch(&doc, pal, QStringLiteral("Mine"), QColor(1, 2, 3));
        card.setTo(added);
        QCOMPARE(card.countNow().objects, 1);
        QCOMPARE(card.countText(), QStringLiteral("1 line or fill in 1 drawing."));
        // Undo takes the target away: the card must not offer it any more.
        doc.undoStack()->undo();
        QVERIFY(card.to() != added);
        QVERIFY(doc.scene().palettes.resolve(card.to()));
        QCOMPARE(card.from(), red);
        // A lock changes the count at once.
        doc.modifyLayer(l->uid, QStringLiteral("Lock"), [](Layer &ly) { ly.locked = true; });
        QCOMPARE(card.countNow().objects, 0);
    }

    void collectingReadsLockedLayers()
    {
        Document doc;
        Layer *l = doc.currentLayer();
        const QString name = doc.createDrawing(l->uid, 0);
        Drawing d = l->drawings.at(name);
        d.layer(ArtLayer::Line).strokes.push_back(strokeWith(freeColor(QColor(1, 120, 200))));
        doc.setDrawing(l->uid, d, QStringLiteral("test"));
        l->locked = true;
        QCOMPARE(collectColours(doc, Scope::Layer), QVector<QColor>({ QColor(1, 120, 200) }));
    }

    void deleteKeyTakesOnlyMarkedColours()
    {
        Document doc;
        AppContext ctx;
        ctx.doc = &doc;
        ColourPanel panel(ctx);
        panel.resize(262, 700);
        panel.show();
        const Palette &p = doc.scene().palettes.palettes.first();
        const Uid uid = p.uid;
        const QPoint at = panel.view()->swatchRect(uid, p.swatches.at(5).id).center();
        auto claimsDelete = [&]() {
            QKeyEvent e(QEvent::ShortcutOverride, Qt::Key_Delete, Qt::NoModifier);
            e.ignore();
            QApplication::sendEvent(panel.view(), &e);
            return e.isAccepted();
        };
        QTest::mouseClick(panel.view(), Qt::LeftButton, {}, at);
        QVERIFY(!claimsDelete()); // Only chosen to paint with
        QTest::mouseClick(panel.view(), Qt::LeftButton, Qt::ControlModifier, at);
        QTest::mouseClick(panel.view(), Qt::LeftButton, Qt::ControlModifier, at);
        QVERIFY(claimsDelete());
    }

    void cardCountsPaintedArt()
    {
        Document doc;
        Layer *l = doc.currentLayer();
        const Palette &p = doc.scene().palettes.palettes.first();
        const ColorId red = p.swatches.at(5).id;
        const QString name = doc.createDrawing(l->uid, 0);
        Drawing d = l->drawings.at(name);
        QImage img(8, 8, QImage::Format_ARGB32_Premultiplied);
        img.fill(p.swatches.at(5).color);
        d.layer(ArtLayer::Colour).bitmap.setImage(img);
        doc.setDrawing(l->uid, d, QStringLiteral("test"));
        SwatchCard card(&doc, p.uid, red);
        card.countUseNow();
        QCOMPARE(card.useText(), QStringLiteral("Painted in 1 drawing."));
    }

    void undoingADeleteGivesTheColourInHandBack()
    {
        Document doc;
        const Palette &p = doc.scene().palettes.palettes.first();
        const Uid pal = p.uid;
        const ColorId red = p.swatches.at(5).id;
        doc.setCurrentColor(red);
        removeColours(&doc, pal, { red });
        QVERIFY(isFreeColor(doc.currentColor()));
        doc.undoStack()->undo();
        QCOMPARE(doc.currentColor(), red);
        doc.undoStack()->redo();
        QVERIFY(isFreeColor(doc.currentColor()));
    }

    void panelRobustness()
    {
        Document doc;
        AppContext ctx;
        ctx.doc = &doc;
        ColourPanel panel(ctx);
        QVERIFY(panel.minimumSizeHint().width() < 250);
        panel.resize(240, 700);
        panel.show();
        QCOMPARE(panel.view()->palettes().size(), 1);
        panel.newPalette();
        QCOMPARE(panel.view()->palettes().size(), 2);
        panel.clonePalette();
        QCOMPARE(panel.view()->palettes().size(), 3);
        panel.movePalette(1);
        panel.deletePalette();
        QCOMPARE(panel.view()->palettes().size(), 2);
        panel.addColour(panel.currentPalette());
        // Tint preview + apply
        TintParams t;
        t.tint = Qt::red;
        t.amount = 50;
        panel.setTintParams(t);
        QVERIFY(panel.applyTint() > 0);
        // Reset the document
        doc.resetScene(Scene::createDefault());
        QCOMPARE(panel.view()->palettes().size(), 1);
        // Empty palette list must not crash
        doc.modifyPalettes(QStringLiteral("clear"), [](PaletteList &l) { l.palettes.clear(); });
        QCOMPARE(panel.view()->palettes().size(), 0);
    }
};

QTEST_MAIN(TestColour)
#include "tst_colour.moc"
