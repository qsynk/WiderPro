// Regression tests for the audit leftovers: sub-layer content in non-tool operations,
// redo history on cancelled strokes in empty cells, and ShortcutOverride modifiers.
#include "app/CommandRegistry.h"
#include "core/Document.h"
#include "panels/PanelRegistry.h"
#include "panels/colour/ColourOps.h"
#include "panels/library/LibraryOps.h"
#include "panels/timesheet/TimesheetPanel.h"
#include "panels/xsheet/SubstitutionsPanel.h"
#include "panels/xsheet/XsheetPanel.h"
#include "render/Renderer.h"
#include "tools/ToolSupport.h"

#include <QKeyEvent>
#include <QListWidget>
#include <QSettings>
#include <QTemporaryDir>
#include <QTest>
#include <QUndoStack>

using namespace wp;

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

FillRegion rectFill(ColorId c, const QRectF &r)
{
    FillRegion f;
    f.uid = newUid();
    f.color = c;
    f.path.addRect(r);
    return f;
}

bool overrideAccepted(QWidget *w, int key, Qt::KeyboardModifiers mods)
{
    QKeyEvent ev(QEvent::ShortcutOverride, key, mods);
    ev.ignore();
    QCoreApplication::sendEvent(w, &ev);
    return ev.isAccepted();
}

bool hasInk(const QImage &img, const QColor &background)
{
    for (int y = 0; y < img.height(); ++y)
        for (int x = 0; x < img.width(); ++x)
            if (img.pixelColor(x, y).rgb() != background.rgb())
                return true;
    return false;
}

// Layer with one sub-layer and a drawing whose only content lives in it.
struct SubFixture {
    Document doc;
    Layer *layer = nullptr;
    Uid sub = 0;
    QString name;
    ColorId colour = 0;
    SubFixture()
    {
        layer = doc.currentLayer();
        layer->artMode.fill(ArtMode::Vector);
        const Palette &p = doc.scene().palettes.palettes.first();
        colour = p.swatches.at(5).id;
        sub = doc.addSubLayer(layer->uid, QStringLiteral("Rough"), SubLayerDef::Role::Normal,
            ArtLayer::Line, ArtMode::Vector);
        name = doc.createDrawing(layer->uid, 0);
        Drawing d = layer->drawings.at(name);
        d.subArt[sub].fills.push_back(rectFill(colour, QRectF(0, 0, 100, 100)));
        doc.setDrawing(layer->uid, d, QStringLiteral("test"));
    }
};

} // namespace

class TstAuditLeftovers : public QObject {
    Q_OBJECT

private slots:
    void initTestCase()
    {
        m_dir = new QTemporaryDir;
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_dir->path());
    }
    void cleanupTestCase() { delete m_dir; }

    void recolourCoversSubLayers()
    {
        SubFixture f;
        const Palette &p = f.doc.scene().palettes.palettes.first();
        const ColorId to = p.swatches.at(8).id;
        Drawing d = f.layer->drawings.at(f.name);
        d.subArt[f.sub].strokes.push_back(strokeWith(f.colour));
        f.doc.setDrawing(f.layer->uid, d, QStringLiteral("test"));
        const int steps = f.doc.undoStack()->count();
        QCOMPARE(colourops::recolourDrawings(&f.doc, f.colour, to, false), 1);
        QCOMPARE(f.doc.undoStack()->count(), steps + 1);
        const ArtContent &a = f.layer->drawings.at(f.name).subArt.at(f.sub);
        QCOMPARE(a.fills[0].color, to);
        QCOMPARE(a.strokes[0].color, to);
        f.doc.undoStack()->undo();
        QCOMPARE(f.layer->drawings.at(f.name).subArt.at(f.sub).fills[0].color, f.colour);
    }

    void substitutionThumbnailShowsSubLayer()
    {
        SubFixture f;
        AppContext ctx;
        ctx.doc = &f.doc;
        DrawingSubstitutionsPanel panel(ctx);
        QCOMPARE(panel.itemCount(), 1);
        auto *list = panel.findChild<QListWidget *>();
        QVERIFY(list);
        const QPixmap pm = list->item(0)->icon().pixmap(QSize(64, 64));
        QVERIFY(hasInk(pm.toImage().convertToFormat(QImage::Format_ARGB32), Qt::white));
    }

    void thumbnailsUseVisibleSubLayersInOrder()
    {
        SubFixture f;
        const Palette &p = f.doc.scene().palettes.palettes.first();
        const ColorId other = p.swatches.at(8).id;
        // Second sub-layer on the Underlay, covered by the sub-layer on Line.
        const Uid under = f.doc.addSubLayer(f.layer->uid, QStringLiteral("Under"),
            SubLayerDef::Role::Normal, ArtLayer::Underlay, ArtMode::Vector);
        Drawing d = f.layer->drawings.at(f.name);
        d.subArt[under].fills.push_back(rectFill(other, QRectF(0, 0, 100, 100)));
        f.doc.setDrawing(f.layer->uid, d, QStringLiteral("test"));
        const Drawing &dr = f.layer->drawings.at(f.name);
        const PaletteList &pal = f.doc.scene().palettes;
        const QSize sz(40, 40);
        QImage img = Renderer::renderThumbnail(*f.layer, dr, pal, sz, Qt::white);
        QImage ref(sz, QImage::Format_ARGB32_Premultiplied);
        ref.fill(Qt::white);
        QVERIFY(img != ref);
        const QColor centre = img.pixelColor(20, 20);
        QCOMPARE(centre.rgb(), pal.colorOf(f.colour).rgb()); // Line sub-layer is in front

        // Hidden sub-layers are not drawn.
        f.doc.modifySubLayer(f.layer->uid, f.sub, QStringLiteral("hide"),
            [](SubLayerDef &d2) { d2.visible = false; });
        img = Renderer::renderThumbnail(*f.layer, f.layer->drawings.at(f.name), pal, sz, Qt::white);
        QCOMPARE(img.pixelColor(20, 20).rgb(), pal.colorOf(other).rgb());

        // Library thumbnails go through the same path.
        f.doc.modifySubLayer(f.layer->uid, f.sub, QStringLiteral("show"),
            [](SubLayerDef &d2) { d2.visible = true; });
        QTemporaryDir dir;
        const QString file = library::saveLayerToLibrary(
            &f.doc, *f.layer, dir.path(), QStringLiteral("t"));
        QVERIFY(!file.isEmpty());
        const QImage lib = library::templateThumbnail(file, sz);
        QVERIFY(!lib.isNull());
        QCOMPARE(lib.pixelColor(lib.width() / 2, lib.height() / 2).rgb(),
            pal.colorOf(f.colour).rgb());
    }

    void clearArtClearsCurrentSubLayer()
    {
        SubFixture f;
        const wp::CommandInfo *clear = nullptr;
        const QVector<CommandInfo> cmds = CommandRegistry::commands();
        for (const CommandInfo &c : cmds)
            if (c.id == QLatin1String("drawing.clearArt"))
                clear = &c;
        QVERIFY(clear);
        f.doc.setCurrentSubLayer(f.sub);
        AppContext ctx;
        ctx.doc = &f.doc;
        clear->run(ctx);
        QVERIFY(f.layer->drawings.at(f.name).subArt.at(f.sub).isEmpty());
    }

    void cancelOnEmptyCellKeepsRedo()
    {
        Document doc;
        Layer *l = doc.currentLayer();
        l->artMode.fill(ArtMode::Vector);
        doc.setCurrentFrame(0);
        doc.createDrawing(l->uid, 0);
        doc.undoStack()->undo(); // Leaves a redo entry; cell 0 is empty again
        QVERIFY(doc.undoStack()->canRedo());
        const int index = doc.undoStack()->index();
        const int count = doc.undoStack()->count();
        const QVector<QString> exposure = l->exposure;
        const size_t drawings = l->drawings.size();

        DrawingEdit edit(&doc);
        QVERIFY(edit.begin());
        VectorStroke s = strokeWith(doc.currentColor());
        edit.art().strokes.push_back(s);
        edit.touch();
        edit.cancel();

        QVERIFY(doc.undoStack()->canRedo());
        QCOMPARE(doc.undoStack()->index(), index);
        QCOMPARE(doc.undoStack()->count(), count);
        QCOMPARE(l->exposure, exposure);
        QCOMPARE(l->drawings.size(), drawings);
        doc.undoStack()->redo();
        QVERIFY(l->drawingAt(0));
    }

    void commitOnEmptyCellUndoRedo()
    {
        Document doc;
        Layer *l = doc.currentLayer();
        l->artMode.fill(ArtMode::Vector);
        doc.setCurrentFrame(0);
        DrawingEdit edit(&doc);
        QVERIFY(edit.begin());
        QVERIFY(l->drawingAt(0)); // Visible while editing
        edit.art().strokes.push_back(strokeWith(doc.currentColor()));
        edit.commit(QStringLiteral("Stroke"));
        QCOMPARE(l->drawingAt(0)->layer(doc.currentArtLayer()).strokes.size(), 1);
        QCOMPARE(doc.undoStack()->count(), 1); // One "Draw" step
        doc.undoStack()->undo();
        QVERIFY(!l->drawingAt(0));
        QVERIFY(l->drawings.empty());
        doc.undoStack()->redo();
        QCOMPARE(l->drawingAt(0)->layer(doc.currentArtLayer()).strokes.size(), 1);
    }

    void xsheetOverrideLeavesChords()
    {
        Document doc;
        AppContext ctx;
        ctx.doc = &doc;
        XsheetPanel panel(ctx);
        QVERIFY(overrideAccepted(&panel, Qt::Key_Delete, Qt::NoModifier));
        QVERIFY(overrideAccepted(&panel, Qt::Key_Return, Qt::NoModifier));
        QVERIFY(!overrideAccepted(&panel, Qt::Key_Delete, Qt::ControlModifier));
        QVERIFY(!overrideAccepted(&panel, Qt::Key_Backspace, Qt::AltModifier));
        QVERIFY(!overrideAccepted(&panel, Qt::Key_Return, Qt::ControlModifier));
    }

    void timesheetOverrideLeavesChords()
    {
        Document doc;
        AppContext ctx;
        ctx.doc = &doc;
        TimesheetPanel panel(ctx);
        TimesheetView *v = panel.view();
        QVERIFY(overrideAccepted(v, Qt::Key_Delete, Qt::NoModifier));
        QVERIFY(overrideAccepted(v, Qt::Key_Left, Qt::NoModifier));
        QVERIFY(!overrideAccepted(v, Qt::Key_Delete, Qt::ControlModifier));
        QVERIFY(!overrideAccepted(v, Qt::Key_Left, Qt::ControlModifier));
        QVERIFY(!overrideAccepted(v, Qt::Key_Return, Qt::ControlModifier));
    }

private:
    QTemporaryDir *m_dir = nullptr;
};

QTEST_MAIN(TstAuditLeftovers)
#include "tst_audit_leftovers.moc"
