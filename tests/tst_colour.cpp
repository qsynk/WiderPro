#include "core/Document.h"
#include "panels/colour/ColourOps.h"
#include "panels/colour/ColourPanel.h"
#include "widgets/colour/ColourEditor.h"
#include "widgets/colour/ColourWidgets.h"
#include "widgets/colour/SwatchView.h"

#include <QListWidget>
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

    void editorMergesUndo()
    {
        Document doc;
        AppContext ctx;
        ctx.doc = &doc;
        ColourPanel panel(ctx);
        const Palette &p = doc.scene().palettes.palettes.first();
        const ColorId id = p.swatches.at(5).id;
        doc.setCurrentColor(id);
        QCOMPARE(panel.editor()->swatch().id, id);
        auto *picker = panel.editor()->findChild<HsvPicker *>();
        QVERIFY(picker);
        const int before = doc.undoStack()->count();
        emit picker->hsvChanged(10, 0.5, 0.5);
        emit picker->hsvChanged(20, 0.6, 0.6);
        emit picker->hsvChanged(30, 0.7, 0.7);
        emit picker->released();
        QCOMPARE(doc.undoStack()->count(), before + 1);
        const QColor expected = QColor::fromHsvF(30 / 360.0, 0.7, 0.7);
        QCOMPARE(doc.scene().palettes.colorOf(id).rgb(), expected.rgb());
        // A second drag is a separate step.
        emit picker->hsvChanged(100, 0.2, 0.9);
        emit picker->released();
        QCOMPARE(doc.undoStack()->count(), before + 2);
        doc.undoStack()->undo();
        QCOMPARE(doc.scene().palettes.colorOf(id).rgb(), expected.rgb());
        doc.undoStack()->undo();
        QCOMPARE(doc.scene().palettes.colorOf(id), p.swatches.at(5).color);

        // Numeric entry through the editor API
        panel.editor()->setColor(QColor(200, 100, 50, 128));
        QCOMPARE(doc.scene().palettes.colorOf(id), QColor(200, 100, 50, 128));
    }

    void gradientStops()
    {
        Document doc;
        AppContext ctx;
        ctx.doc = &doc;
        ColourPanel panel(ctx);
        const ColorId id = doc.scene().palettes.palettes.first().swatches.first().id;
        doc.setCurrentColor(id);
        panel.editor()->setType(Swatch::Type::LinearGradient);
        const Swatch *s = doc.scene().palettes.resolve(id);
        QCOMPARE(s->type, Swatch::Type::LinearGradient);
        QCOMPARE(s->stops.size(), 2);
        auto *bar = panel.editor()->gradientBar();
        bar->addStopAt(0.5);
        QCOMPARE(doc.scene().palettes.resolve(id)->stops.size(), 3);
        bar->setSelected(1);
        panel.editor()->setColor(QColor(255, 0, 0));
        QCOMPARE(doc.scene().palettes.resolve(id)->stops[1].second, QColor(255, 0, 0));
        QVERIFY(bar->removeSelected());
        QCOMPARE(doc.scene().palettes.resolve(id)->stops.size(), 2);
        QVERIFY(!bar->removeSelected()); // At least two stops
        panel.editor()->setAngle(45);
        QCOMPARE(doc.scene().palettes.resolve(id)->gradientAngle, 45.0);
        panel.editor()->setType(Swatch::Type::RadialGradient);
        QCOMPARE(doc.scene().palettes.resolve(id)->type, Swatch::Type::RadialGradient);
        panel.editor()->setType(Swatch::Type::Solid);
        QCOMPARE(doc.scene().palettes.resolve(id)->type, Swatch::Type::Solid);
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

    void optionalScreenshot()
    {
        const QByteArray out = qgetenv("WP_COLOUR_SHOT");
        if (out.isEmpty())
            QSKIP("set WP_COLOUR_SHOT=<png> to render the panel");
        Document doc;
        AppContext ctx;
        ctx.doc = &doc;
        ColourPanel panel(ctx);
        panel.resize(280, 1250);
        panel.show();
        QVERIFY(QTest::qWaitForWindowExposed(&panel));
        doc.setCurrentColor(doc.scene().palettes.palettes.first().swatches.at(10).id);
        panel.editor()->setType(Swatch::Type::LinearGradient);
        panel.grab().save(QString::fromLocal8Bit(out));
        panel.resize(520, 900);
        panel.setListMode(true);
        QTest::qWait(50);
        panel.grab().save(QString::fromLocal8Bit(out) + QStringLiteral(".wide.png"));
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
        QVERIFY(panel.paletteList()->count() == 1);
        panel.newPalette();
        QCOMPARE(panel.paletteList()->count(), 2);
        panel.clonePalette();
        QCOMPARE(panel.paletteList()->count(), 3);
        panel.movePalette(1);
        panel.deletePalette();
        QCOMPARE(panel.paletteList()->count(), 2);
        panel.addSwatchFromEditor();
        panel.setListMode(true);
        QCOMPARE(panel.swatchView()->mode(), SwatchView::Mode::List);
        panel.setListMode(false);
        // Tint preview + apply
        TintParams t;
        t.tint = Qt::red;
        t.amount = 50;
        panel.setTintParams(t);
        QVERIFY(panel.applyTint() > 0);
        // Reset the document
        doc.resetScene(Scene::createDefault());
        QCOMPARE(panel.paletteList()->count(), 1);
        // Empty palette list must not crash
        doc.modifyPalettes(QStringLiteral("clear"), [](PaletteList &l) { l.palettes.clear(); });
        QCOMPARE(panel.paletteList()->count(), 0);
        QVERIFY(!panel.editor()->isEnabled());
    }
};

QTEST_MAIN(TestColour)
#include "tst_colour.moc"
