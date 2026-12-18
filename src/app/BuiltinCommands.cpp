// Menu commands that only need the Document / canvas / playback APIs.
// Feature modules register their own commands next to their code.

#include "app/CommandRegistry.h"
#include "app/MainWindow.h"
#include "app/PlaybackController.h"
#include "canvas/CanvasView.h"
#include "core/Document.h"
#include "tools/ToolManager.h"
#include "version.h"

#include <QApplication>
#include <QInputDialog>
#include <QMessageBox>
#include <QStatusBar>
#include <QUndoStack>

#include <algorithm>

using wp::AppContext;
using wp::CommandInfo;

namespace {

wp::MainWindow *mw(const AppContext &ctx)
{
    return qobject_cast<wp::MainWindow *>(ctx.window);
}

wp::ShortcutSpec keys(const char *s)
{
    return wp::ShortcutSpec(s);
}

bool canvasHasFocus(const AppContext &ctx)
{
    QWidget *f = QApplication::focusWidget();
    return !f || f == ctx.canvas || ctx.canvas->isAncestorOf(f) || f == ctx.window;
}

void editAction(const AppContext &ctx, wp::EditAction a)
{
    if (wp::Tool *t = ctx.tools->currentTool(); t && t->handleEditAction(a))
        return;
    // Fall back to the selection tool's behaviour when another tool is active.
    if (a == wp::EditAction::SelectAll || a == wp::EditAction::Paste) {
        if (wp::Tool *select = ctx.tools->tool(QStringLiteral("select"))) {
            ctx.tools->setCurrentTool(select);
            select->handleEditAction(a);
        }
    }
}

bool hasDrawingLayer(const AppContext &ctx)
{
    wp::Layer *l = ctx.doc->currentLayer();
    return l && l->isDrawingLayer();
}

bool hasDrawing(const AppContext &ctx)
{
    return ctx.doc->currentDrawing() != nullptr;
}

void toggleView(const AppContext &ctx, bool wp::ViewOptions::*member)
{
    wp::ViewOptions v = ctx.doc->viewOptions();
    v.*member = !(v.*member);
    ctx.doc->setViewOptions(v);
}

std::function<bool(const AppContext &)> viewChecked(bool wp::ViewOptions::*member)
{
    return [member](const AppContext &ctx) { return ctx.doc->viewOptions().*member; };
}

// Runs fn for every selected layer/frame range (or the current cell).
template <typename Fn> void forSelectedCells(const AppContext &ctx, Fn fn)
{
    const wp::CellSelection sel = ctx.doc->effectiveCellSelection();
    ctx.doc->beginMacro(QObject::tr("Timeline Edit"));
    for (wp::Uid uid : sel.layers) {
        wp::Layer *l = ctx.doc->scene().findLayer(uid);
        if (l && l->isDrawingLayer())
            fn(l, sel.from, sel.to);
    }
    ctx.doc->endMacro();
}

void setArtLayer(const AppContext &ctx, wp::ArtLayer a)
{
    ctx.doc->setCurrentArtLayer(a);
}

void markDrawing(const AppContext &ctx, wp::DrawingMark mark)
{
    if (wp::Drawing *d = ctx.doc->currentDrawing())
        ctx.doc->setDrawingMark(ctx.doc->currentLayerUid(), d->name, mark);
}

void addEffect(const AppContext &ctx, wp::LayerEffect::Type type)
{
    wp::Layer *l = ctx.doc->currentLayer();
    if (!l)
        return;
    ctx.doc->modifyLayer(l->uid, QObject::tr("Add Effect"),
        [type](wp::Layer &layer) { layer.effects.push_back(wp::LayerEffect::create(type)); });
    if (auto *w = mw(ctx))
        w->showPanel(QStringLiteral("layerproperties"));
}

void moveLayerBy(const AppContext &ctx, int delta)
{
    wp::Layer *l = ctx.doc->currentLayer();
    if (!l || !l->parent)
        return;
    const int idx = l->indexInParent() + delta;
    if (idx < 0 || idx >= int(l->parent->children.size()))
        return;
    ctx.doc->moveLayer(l->uid, l->parent->uid, idx);
}

} // namespace

// ---- File -------------------------------------------------------------------
WP_REGISTER_COMMAND({ "file.new", QT_TRANSLATE_NOOP("wp::Commands", "&New Scene"), "File", 100,
    QKeySequence::New, [](const AppContext &c) { mw(c)->newScene(); } })
WP_REGISTER_COMMAND({ "file.open", QT_TRANSLATE_NOOP("wp::Commands", "&Open..."), "File", 110,
    QKeySequence::Open, [](const AppContext &c) { mw(c)->openDialog(); } })
WP_REGISTER_COMMAND({ "file.save", QT_TRANSLATE_NOOP("wp::Commands", "&Save"), "File", 200,
    QKeySequence::Save, [](const AppContext &c) { mw(c)->save(); } })
WP_REGISTER_COMMAND({ "file.saveAs", QT_TRANSLATE_NOOP("wp::Commands", "Save &As..."), "File", 210,
    keys("Ctrl+Shift+S"), [](const AppContext &c) { mw(c)->saveAs(); } })
WP_REGISTER_COMMAND({ "file.saveIncremental", QT_TRANSLATE_NOOP("wp::Commands", "Save Incremental"),
    "File", 220, keys("Ctrl+Alt+S"), [](const AppContext &c) { mw(c)->saveIncremental(); } })
WP_REGISTER_COMMAND({ "file.quit", QT_TRANSLATE_NOOP("wp::Commands", "&Quit"), "File", 900,
    QKeySequence::Quit, [](const AppContext &c) { c.window->close(); } })

// ---- Edit -------------------------------------------------------------------
WP_REGISTER_COMMAND(
    { "edit.undo", QT_TRANSLATE_NOOP("wp::Commands", "&Undo"), "Edit", 100, QKeySequence::Undo,
        [](const AppContext &c) {
            if (wp::Tool *t = c.tools->currentTool())
                t->cancel();
            c.doc->undoStack()->undo();
        },
        [](const AppContext &c) { return c.doc->undoStack()->canUndo(); } })
WP_REGISTER_COMMAND({ "edit.redo", QT_TRANSLATE_NOOP("wp::Commands", "&Redo"), "Edit", 110,
    QKeySequence::Redo, [](const AppContext &c) { c.doc->undoStack()->redo(); },
    [](const AppContext &c) { return c.doc->undoStack()->canRedo(); } })
WP_REGISTER_COMMAND({ "edit.cut", QT_TRANSLATE_NOOP("wp::Commands", "Cu&t"), "Edit", 200,
    QKeySequence::Cut, [](const AppContext &c) {
        if (canvasHasFocus(c))
            editAction(c, wp::EditAction::Cut);
    } })
WP_REGISTER_COMMAND({ "edit.copy", QT_TRANSLATE_NOOP("wp::Commands", "&Copy"), "Edit", 210,
    QKeySequence::Copy, [](const AppContext &c) {
        if (canvasHasFocus(c))
            editAction(c, wp::EditAction::Copy);
    } })
WP_REGISTER_COMMAND({ "edit.paste", QT_TRANSLATE_NOOP("wp::Commands", "&Paste"), "Edit", 220,
    QKeySequence::Paste, [](const AppContext &c) {
        if (canvasHasFocus(c))
            editAction(c, wp::EditAction::Paste);
    } })
WP_REGISTER_COMMAND({ "edit.delete", QT_TRANSLATE_NOOP("wp::Commands", "&Delete"), "Edit", 230,
    QKeySequence::Delete, [](const AppContext &c) {
        if (canvasHasFocus(c))
            editAction(c, wp::EditAction::Delete);
    } })
WP_REGISTER_COMMAND({ "edit.selectAll", QT_TRANSLATE_NOOP("wp::Commands", "Select &All"), "Edit",
    300, QKeySequence::SelectAll, [](const AppContext &c) {
        if (canvasHasFocus(c))
            editAction(c, wp::EditAction::SelectAll);
    } })
WP_REGISTER_COMMAND({ "edit.deselect", QT_TRANSLATE_NOOP("wp::Commands", "Deselect"), "Edit", 310,
    keys("Ctrl+Shift+A"), [](const AppContext &c) { editAction(c, wp::EditAction::Deselect); } })
WP_REGISTER_COMMAND(
    { "edit.flipH", QT_TRANSLATE_NOOP("wp::Commands", "Flip Horizontal"), "Edit/Transform", 400,
        keys("4"), [](const AppContext &c) { editAction(c, wp::EditAction::FlipHorizontal); } })
WP_REGISTER_COMMAND(
    { "edit.flipV", QT_TRANSLATE_NOOP("wp::Commands", "Flip Vertical"), "Edit/Transform", 410,
        keys("5"), [](const AppContext &c) { editAction(c, wp::EditAction::FlipVertical); } })
WP_REGISTER_COMMAND(
    { "edit.rotateCW", QT_TRANSLATE_NOOP("wp::Commands", "Rotate 90° CW"), "Edit/Transform", 420,
        keys("Ctrl+7"), [](const AppContext &c) { editAction(c, wp::EditAction::Rotate90CW); } })
WP_REGISTER_COMMAND(
    { "edit.rotateCCW", QT_TRANSLATE_NOOP("wp::Commands", "Rotate 90° CCW"), "Edit/Transform", 430,
        keys("Ctrl+9"), [](const AppContext &c) { editAction(c, wp::EditAction::Rotate90CCW); } })

// ---- View -------------------------------------------------------------------
WP_REGISTER_COMMAND({ "view.zoomIn", QT_TRANSLATE_NOOP("wp::Commands", "Zoom &In"), "View", 100,
    keys("2"), [](const AppContext &c) { c.canvas->zoomIn(); }, {}, {}, "actions/zoom-in" })
WP_REGISTER_COMMAND({ "view.zoomOut", QT_TRANSLATE_NOOP("wp::Commands", "Zoom &Out"), "View", 110,
    keys("1"), [](const AppContext &c) { c.canvas->zoomOut(); }, {}, {}, "actions/zoom-out" })
WP_REGISTER_COMMAND({ "view.zoom100", QT_TRANSLATE_NOOP("wp::Commands", "Actual Size (100%)"),
    "View", 120, keys("Ctrl+0"), [](const AppContext &c) { c.canvas->setZoom(1.0); } })
WP_REGISTER_COMMAND({ "view.reset", QT_TRANSLATE_NOOP("wp::Commands", "&Reset View"), "View", 130,
    keys("Shift+M"), [](const AppContext &c) { c.canvas->resetView(); }, {}, {}, "actions/fit" })
WP_REGISTER_COMMAND({ "view.frameSelection", QT_TRANSLATE_NOOP("wp::Commands", "&Frame Drawing"),
    "View", 140, keys("Shift+F"), [](const AppContext &c) { c.canvas->frameCurrentDrawing(); } })
WP_REGISTER_COMMAND(
    { "view.rotateCW", QT_TRANSLATE_NOOP("wp::Commands", "Rotate View Clockwise"), "View", 200,
        keys("V"), [](const AppContext &c) { c.canvas->setRotation(c.canvas->rotation() + 15); } })
WP_REGISTER_COMMAND({ "view.rotateCCW",
    QT_TRANSLATE_NOOP("wp::Commands", "Rotate View Counter-Clockwise"), "View", 210, keys("C"),
    [](const AppContext &c) { c.canvas->setRotation(c.canvas->rotation() - 15); } })
WP_REGISTER_COMMAND({ "view.resetRotation", QT_TRANSLATE_NOOP("wp::Commands", "Reset Rotation"),
    "View", 220, keys("Shift+X"), [](const AppContext &c) { c.canvas->resetRotation(); } })
WP_REGISTER_COMMAND({ "view.mirror", QT_TRANSLATE_NOOP("wp::Commands", "&Mirror View"), "View", 230,
    keys("Shift+H"), [](const AppContext &c) { c.canvas->setMirrored(!c.canvas->isMirrored()); },
    {}, [](const AppContext &c) { return c.canvas->isMirrored(); }, "actions/mirror" })
WP_REGISTER_COMMAND({ "view.onionSkin", QT_TRANSLATE_NOOP("wp::Commands", "&Onion Skin"), "View",
    300, keys("Alt+O"),
    [](const AppContext &c) {
        wp::OnionSkinSettings s = c.doc->onionSkin();
        s.enabled = !s.enabled;
        c.doc->setOnionSkin(s);
    },
    {}, [](const AppContext &c) { return c.doc->onionSkin().enabled; }, "actions/onion-skin" })
WP_REGISTER_COMMAND({ "view.lightTable", QT_TRANSLATE_NOOP("wp::Commands", "&Light Table"), "View",
    310, keys("Shift+L"), [](const AppContext &c) { toggleView(c, &wp::ViewOptions::lightTable); },
    {}, viewChecked(&wp::ViewOptions::lightTable), "actions/light-table" })
WP_REGISTER_COMMAND({ "view.grid", QT_TRANSLATE_NOOP("wp::Commands", "&Grid"), "View", 320,
    keys("Ctrl+'"), [](const AppContext &c) { toggleView(c, &wp::ViewOptions::showGrid); }, {},
    viewChecked(&wp::ViewOptions::showGrid), "actions/grid" })
WP_REGISTER_COMMAND({ "view.gridSquare", QT_TRANSLATE_NOOP("wp::Commands", "Square Grid"),
    "View/Grid Type", 330, {},
    [](const AppContext &c) {
        auto v = c.doc->viewOptions();
        v.gridType = wp::ViewOptions::GridType::Square;
        v.showGrid = true;
        c.doc->setViewOptions(v);
    },
    {},
    [](const AppContext &c) {
        return c.doc->viewOptions().gridType == wp::ViewOptions::GridType::Square;
    } })
WP_REGISTER_COMMAND(
    { "view.grid12", QT_TRANSLATE_NOOP("wp::Commands", "12-Field Chart"), "View/Grid Type", 331, {},
        [](const AppContext &c) {
            auto v = c.doc->viewOptions();
            v.gridType = wp::ViewOptions::GridType::Field12;
            v.showGrid = true;
            c.doc->setViewOptions(v);
        },
        {},
        [](const AppContext &c) {
            return c.doc->viewOptions().gridType == wp::ViewOptions::GridType::Field12;
        } })
WP_REGISTER_COMMAND(
    { "view.grid16", QT_TRANSLATE_NOOP("wp::Commands", "16-Field Chart"), "View/Grid Type", 332, {},
        [](const AppContext &c) {
            auto v = c.doc->viewOptions();
            v.gridType = wp::ViewOptions::GridType::Field16;
            v.showGrid = true;
            c.doc->setViewOptions(v);
        },
        {},
        [](const AppContext &c) {
            return c.doc->viewOptions().gridType == wp::ViewOptions::GridType::Field16;
        } })
WP_REGISTER_COMMAND({ "view.snapGrid", QT_TRANSLATE_NOOP("wp::Commands", "Snap to Grid"), "View",
    340, {}, [](const AppContext &c) { toggleView(c, &wp::ViewOptions::snapToGrid); }, {},
    viewChecked(&wp::ViewOptions::snapToGrid) })
WP_REGISTER_COMMAND({ "view.safeAreas", QT_TRANSLATE_NOOP("wp::Commands", "&Safe Areas"), "View",
    350, {}, [](const AppContext &c) { toggleView(c, &wp::ViewOptions::showSafeAreas); }, {},
    viewChecked(&wp::ViewOptions::showSafeAreas) })
WP_REGISTER_COMMAND({ "view.cameraMask", QT_TRANSLATE_NOOP("wp::Commands", "Camera &Mask"), "View",
    360, {}, [](const AppContext &c) { toggleView(c, &wp::ViewOptions::showCameraMask); }, {},
    viewChecked(&wp::ViewOptions::showCameraMask) })
WP_REGISTER_COMMAND({ "view.showStrokes", QT_TRANSLATE_NOOP("wp::Commands", "Show &Strokes"),
    "View", 370, keys("K"),
    [](const AppContext &c) { toggleView(c, &wp::ViewOptions::showInvisibleStrokes); }, {},
    viewChecked(&wp::ViewOptions::showInvisibleStrokes) })
WP_REGISTER_COMMAND({ "view.guides", QT_TRANSLATE_NOOP("wp::Commands", "Show &Guides"), "View", 380,
    {}, [](const AppContext &c) { toggleView(c, &wp::ViewOptions::showGuides); }, {},
    viewChecked(&wp::ViewOptions::showGuides) })
WP_REGISTER_COMMAND({ "view.alignGuides", QT_TRANSLATE_NOOP("wp::Commands", "&Align with Guides"),
    "View", 390, keys("Shift+G"),
    [](const AppContext &c) { toggleView(c, &wp::ViewOptions::alignWithGuides); }, {},
    viewChecked(&wp::ViewOptions::alignWithGuides) })
WP_REGISTER_COMMAND({ "view.currentArtOnly",
    QT_TRANSLATE_NOOP("wp::Commands", "Highlight Current Art Layer"), "View", 395, {},
    [](const AppContext &c) { toggleView(c, &wp::ViewOptions::showCurrentArtLayerOnly); }, {},
    viewChecked(&wp::ViewOptions::showCurrentArtLayerOnly) })

// ---- Drawing ----------------------------------------------------------------
WP_REGISTER_COMMAND({ "drawing.new", QT_TRANSLATE_NOOP("wp::Commands", "&New Drawing"), "Drawing",
    100, keys("Alt+Shift+R"),
    [](const AppContext &c) {
        c.doc->createDrawing(c.doc->currentLayerUid(), c.doc->currentFrame());
    },
    hasDrawingLayer })
WP_REGISTER_COMMAND({ "drawing.duplicate", QT_TRANSLATE_NOOP("wp::Commands", "&Duplicate Drawing"),
    "Drawing", 110, keys("Alt+Shift+D"),
    [](const AppContext &c) {
        c.doc->createDrawing(c.doc->currentLayerUid(), c.doc->currentFrame(), true);
    },
    hasDrawing })
WP_REGISTER_COMMAND(
    { "drawing.rename", QT_TRANSLATE_NOOP("wp::Commands", "&Rename Drawing..."), "Drawing", 120, {},
        [](const AppContext &c) {
            wp::Drawing *d = c.doc->currentDrawing();
            if (!d)
                return;
            bool ok = false;
            const QString name = QInputDialog::getText(c.window, QObject::tr("Rename Drawing"),
                QObject::tr("Drawing name:"), QLineEdit::Normal, d->name, &ok);
            if (ok && !name.trimmed().isEmpty())
                c.doc->renameDrawing(c.doc->currentLayerUid(), d->name, name.trimmed());
        },
        hasDrawing })
WP_REGISTER_COMMAND(
    { "drawing.delete", QT_TRANSLATE_NOOP("wp::Commands", "Delete Drawing"), "Drawing", 130, {},
        [](const AppContext &c) {
            if (wp::Drawing *d = c.doc->currentDrawing())
                c.doc->deleteDrawing(c.doc->currentLayerUid(), d->name);
        },
        hasDrawing })
WP_REGISTER_COMMAND({ "drawing.clearArt",
    QT_TRANSLATE_NOOP("wp::Commands", "Clear Current Art Layer"), "Drawing", 140, {},
    [](const AppContext &c) {
        wp::Drawing *d = c.doc->currentDrawing();
        if (!d)
            return;
        const std::optional<wp::Drawing> before = *d;
        // With a sub-layer selected the tools draw into it, so clear that one.
        if (const wp::Uid sub = c.doc->currentSubLayer())
            d->subArt[sub].clear();
        else
            d->layer(c.doc->currentArtLayer()).clear();
        c.doc->commitDrawing(
            c.doc->currentLayerUid(), d->name, before, QObject::tr("Clear Art Layer"));
    },
    hasDrawing })
WP_REGISTER_COMMAND({ "drawing.artOverlay", QT_TRANSLATE_NOOP("wp::Commands", "Overlay Art"),
    "Drawing/Art Layer", 200, keys("Ctrl+Shift+1"),
    [](const AppContext &c) { setArtLayer(c, wp::ArtLayer::Overlay); }, {},
    [](const AppContext &c) { return c.doc->currentArtLayer() == wp::ArtLayer::Overlay; } })
WP_REGISTER_COMMAND(
    { "drawing.artLine", QT_TRANSLATE_NOOP("wp::Commands", "Line Art"), "Drawing/Art Layer", 201,
        keys("Ctrl+Shift+2"), [](const AppContext &c) { setArtLayer(c, wp::ArtLayer::Line); }, {},
        [](const AppContext &c) { return c.doc->currentArtLayer() == wp::ArtLayer::Line; } })
WP_REGISTER_COMMAND({ "drawing.artColour", QT_TRANSLATE_NOOP("wp::Commands", "Colour Art"),
    "Drawing/Art Layer", 202, keys("Ctrl+Shift+3"),
    [](const AppContext &c) { setArtLayer(c, wp::ArtLayer::Colour); }, {},
    [](const AppContext &c) { return c.doc->currentArtLayer() == wp::ArtLayer::Colour; } })
WP_REGISTER_COMMAND({ "drawing.artUnderlay", QT_TRANSLATE_NOOP("wp::Commands", "Underlay Art"),
    "Drawing/Art Layer", 203, keys("Ctrl+Shift+4"),
    [](const AppContext &c) { setArtLayer(c, wp::ArtLayer::Underlay); }, {},
    [](const AppContext &c) { return c.doc->currentArtLayer() == wp::ArtLayer::Underlay; } })
WP_REGISTER_COMMAND({ "drawing.artBitmap", QT_TRANSLATE_NOOP("wp::Commands", "Bitmap Art Layer"),
    "Drawing/Art Layer", 250, {},
    [](const AppContext &c) {
        wp::Layer *l = c.doc->currentLayer();
        if (!l || !l->isDrawingLayer())
            return;
        const int i = int(c.doc->currentArtLayer());
        const wp::ArtMode mode = l->artMode[size_t(i)] == wp::ArtMode::Bitmap ? wp::ArtMode::Vector
                                                                              : wp::ArtMode::Bitmap;
        c.doc->modifyLayer(l->uid, QObject::tr("Change Art Layer Type"),
            [i, mode](wp::Layer &layer) { layer.artMode[size_t(i)] = mode; });
    },
    hasDrawingLayer,
    [](const AppContext &c) {
        wp::Layer *l = c.doc->currentLayer();
        return l && l->isDrawingLayer()
            && l->artMode[size_t(int(c.doc->currentArtLayer()))] == wp::ArtMode::Bitmap;
    } })
WP_REGISTER_COMMAND({ "drawing.markKey", QT_TRANSLATE_NOOP("wp::Commands", "Mark as Key (K)"),
    "Drawing/Mark Drawing", 300, {},
    [](const AppContext &c) { markDrawing(c, wp::DrawingMark::Key); }, hasDrawing })
WP_REGISTER_COMMAND({ "drawing.markBreakdown",
    QT_TRANSLATE_NOOP("wp::Commands", "Mark as Breakdown (B)"), "Drawing/Mark Drawing", 301, {},
    [](const AppContext &c) { markDrawing(c, wp::DrawingMark::Breakdown); }, hasDrawing })
WP_REGISTER_COMMAND({ "drawing.markInBetween",
    QT_TRANSLATE_NOOP("wp::Commands", "Mark as In-Between (I)"), "Drawing/Mark Drawing", 302, {},
    [](const AppContext &c) { markDrawing(c, wp::DrawingMark::InBetween); }, hasDrawing })
WP_REGISTER_COMMAND(
    { "drawing.markNone", QT_TRANSLATE_NOOP("wp::Commands", "Clear Mark"), "Drawing/Mark Drawing",
        303, {}, [](const AppContext &c) { markDrawing(c, wp::DrawingMark::None); }, hasDrawing })

// ---- Animation --------------------------------------------------------------
WP_REGISTER_COMMAND({ "anim.play", QT_TRANSLATE_NOOP("wp::Commands", "&Play / Pause"), "Animation",
    100, keys("Return"), [](const AppContext &c) { c.playback->toggle(); }, {},
    [](const AppContext &c) { return c.playback->isPlaying(); }, "actions/play" })
WP_REGISTER_COMMAND({ "anim.loopSelection", QT_TRANSLATE_NOOP("wp::Commands", "Loop Selected Cells"),
    "Animation", 112, keys("F8"), [](const AppContext &c) {
        if (!c.doc || !c.playback)
            return;
        const auto cells = c.doc->cellSelection();
        const int last = c.doc->scene().frameCount - 1;
        if (cells.isEmpty() || cells.from > last) {
            if (c.window)
                c.window->statusBar()->showMessage(
                    QObject::tr("Select cells in the Timeline or Xsheet to loop."), 4000);
            return;
        }
        // Restart the playback clock even when changing ranges mid-loop.
        c.playback->stop();
        c.playback->setRange(cells.from, std::min(cells.to, last));
        c.playback->setLoop(true);
        c.playback->firstFrame();
        c.playback->play();
    } })
WP_REGISTER_COMMAND({ "anim.clearRange", QT_TRANSLATE_NOOP("wp::Commands", "Clear Playback Range"),
    "Animation", 114, {}, [](const AppContext &c) {
        if (c.playback)
            c.playback->setRange(-1, -1);
    } })
WP_REGISTER_COMMAND({ "anim.loop", QT_TRANSLATE_NOOP("wp::Commands", "&Loop Playback"), "Animation",
    110, {}, [](const AppContext &c) { c.playback->setLoop(!c.playback->loop()); }, {},
    [](const AppContext &c) { return c.playback->loop(); }, "actions/loop" })
WP_REGISTER_COMMAND({ "anim.nextFrame", QT_TRANSLATE_NOOP("wp::Commands", "&Next Frame"),
    "Animation", 120, keys("."), [](const AppContext &c) { c.playback->nextFrame(); } })
WP_REGISTER_COMMAND({ "anim.prevFrame", QT_TRANSLATE_NOOP("wp::Commands", "P&revious Frame"),
    "Animation", 130, keys(","), [](const AppContext &c) { c.playback->previousFrame(); } })
WP_REGISTER_COMMAND({ "anim.firstFrame", QT_TRANSLATE_NOOP("wp::Commands", "&First Frame"),
    "Animation", 140, keys("Home"), [](const AppContext &c) { c.playback->firstFrame(); } })
WP_REGISTER_COMMAND({ "anim.lastFrame", QT_TRANSLATE_NOOP("wp::Commands", "L&ast Frame"),
    "Animation", 150, keys("End"), [](const AppContext &c) { c.playback->lastFrame(); } })
WP_REGISTER_COMMAND({ "anim.nextDrawing", QT_TRANSLATE_NOOP("wp::Commands", "Next Drawing"),
    "Animation", 160, keys("G"), [](const AppContext &c) {
        wp::Layer *l = c.doc->currentLayer();
        if (!l)
            return;
        for (int f : l->drawingChangeFrames())
            if (f > c.doc->currentFrame()) {
                c.doc->setCurrentFrame(f);
                return;
            }
    } })
WP_REGISTER_COMMAND({ "anim.prevDrawing", QT_TRANSLATE_NOOP("wp::Commands", "Previous Drawing"),
    "Animation", 170, keys("F"), [](const AppContext &c) {
        wp::Layer *l = c.doc->currentLayer();
        if (!l)
            return;
        const QList<int> frames = l->drawingChangeFrames();
        const int start = l->exposureStart(c.doc->currentFrame());
        for (auto it = frames.rbegin(); it != frames.rend(); ++it)
            if (*it < start) {
                c.doc->setCurrentFrame(*it);
                return;
            }
    } })
WP_REGISTER_COMMAND({ "anim.insertKey", QT_TRANSLATE_NOOP("wp::Commands", "&Insert Keyframe"),
    "Animation", 200, keys("F6"),
    [](const AppContext &c) {
        c.doc->insertKeyframe(c.doc->currentLayerUid(), c.doc->currentFrame());
    },
    [](const AppContext &c) { return c.doc->currentLayer() != nullptr; }, {}, "actions/keyframe" })
WP_REGISTER_COMMAND({ "anim.deleteKey", QT_TRANSLATE_NOOP("wp::Commands", "&Delete Keyframe"),
    "Animation", 210, keys("F7"),
    [](const AppContext &c) {
        c.doc->removeKeyframes(c.doc->currentLayerUid(), c.doc->currentFrame());
    },
    [](const AppContext &c) {
        wp::Layer *l = c.doc->currentLayer();
        return l && l->transform.hasKeyAt(c.doc->currentFrame());
    } })
WP_REGISTER_COMMAND(
    { "anim.motionKey", QT_TRANSLATE_NOOP("wp::Commands", "Set &Motion Keyframe (Smooth)"),
        "Animation", 220, keys("Ctrl+K"), [](const AppContext &c) {
            wp::Layer *l = c.doc->currentLayer();
            if (!l)
                return;
            const int key = l->transform.hasKeyAt(c.doc->currentFrame())
                ? c.doc->currentFrame()
                : l->transform.channel(wp::Channel::PosX).previousKeyFrame(c.doc->currentFrame());
            c.doc->setKeyInterpolation(
                l->uid, key < 0 ? c.doc->currentFrame() : key, wp::Interpolation::Smooth);
        } })
WP_REGISTER_COMMAND({ "anim.linearKey", QT_TRANSLATE_NOOP("wp::Commands", "Set Linear Keyframe"),
    "Animation", 225, {}, [](const AppContext &c) {
        c.doc->setKeyInterpolation(
            c.doc->currentLayerUid(), c.doc->currentFrame(), wp::Interpolation::Linear);
    } })
WP_REGISTER_COMMAND(
    { "anim.stopKey", QT_TRANSLATE_NOOP("wp::Commands", "Set &Stop-Motion Keyframe"), "Animation",
        230, keys("Ctrl+L"), [](const AppContext &c) {
            c.doc->setKeyInterpolation(
                c.doc->currentLayerUid(), c.doc->currentFrame(), wp::Interpolation::Constant);
        } })
WP_REGISTER_COMMAND({ "anim.animateMode", QT_TRANSLATE_NOOP("wp::Commands", "&Animate Mode"),
    "Animation", 300, {}, [](const AppContext &c) { toggleView(c, &wp::ViewOptions::animateMode); },
    {}, viewChecked(&wp::ViewOptions::animateMode), "actions/animate" })
WP_REGISTER_COMMAND({ "anim.resetTransform",
    QT_TRANSLATE_NOOP("wp::Commands", "Reset Transform at Frame"), "Animation", 310, {},
    [](const AppContext &c) {
        wp::Layer *l = c.doc->currentLayer();
        if (!l)
            return;
        const int f = c.doc->currentFrame();
        c.doc->modifyTransform(l->uid, QObject::tr("Reset Transform"), [f](wp::LayerTransform &t) {
            const double defaults[] = { 0, 0, 0, 0, 1, 1, 0, 0, 0, 100 };
            for (int i = 0; i < wp::kChannelCount; ++i)
                t.channels[i].setValue(f, defaults[i], t.channels[i].isAnimated());
        });
    } })

// ---- Timeline ---------------------------------------------------------------
WP_REGISTER_COMMAND({ "timeline.extendExposure",
    QT_TRANSLATE_NOOP("wp::Commands", "&Extend Exposure"), "Timeline", 100, keys("F5"),
    [](const AppContext &c) {
        forSelectedCells(c, [&](wp::Layer *l, int, int to) { c.doc->extendExposure(l->uid, to); });
    } })
WP_REGISTER_COMMAND({ "timeline.increase", QT_TRANSLATE_NOOP("wp::Commands", "&Increase Exposure"),
    "Timeline", 110, keys("+"), [](const AppContext &c) {
        forSelectedCells(
            c, [&](wp::Layer *l, int from, int) { c.doc->increaseExposure(l->uid, from); });
    } })
WP_REGISTER_COMMAND({ "timeline.decrease", QT_TRANSLATE_NOOP("wp::Commands", "&Decrease Exposure"),
    "Timeline", 120, keys("-"), [](const AppContext &c) {
        forSelectedCells(
            c, [&](wp::Layer *l, int from, int) { c.doc->decreaseExposure(l->uid, from); });
    } })
WP_REGISTER_COMMAND({ "timeline.on1s", QT_TRANSLATE_NOOP("wp::Commands", "Set Exposure on 1s"),
    "Timeline/Set Exposure", 200, {}, [](const AppContext &c) {
        forSelectedCells(c, [&](wp::Layer *l, int from, int to) {
            c.doc->setExposureStep(
                l->uid, from, to == from ? c.doc->scene().frameCount - 1 : to, 1);
        });
    } })
WP_REGISTER_COMMAND({ "timeline.on2s", QT_TRANSLATE_NOOP("wp::Commands", "Set Exposure on 2s"),
    "Timeline/Set Exposure", 201, {}, [](const AppContext &c) {
        forSelectedCells(c, [&](wp::Layer *l, int from, int to) {
            c.doc->setExposureStep(
                l->uid, from, to == from ? c.doc->scene().frameCount - 1 : to, 2);
        });
    } })
WP_REGISTER_COMMAND({ "timeline.on3s", QT_TRANSLATE_NOOP("wp::Commands", "Set Exposure on 3s"),
    "Timeline/Set Exposure", 202, {}, [](const AppContext &c) {
        forSelectedCells(c, [&](wp::Layer *l, int from, int to) {
            c.doc->setExposureStep(
                l->uid, from, to == from ? c.doc->scene().frameCount - 1 : to, 3);
        });
    } })
WP_REGISTER_COMMAND({ "timeline.on4s", QT_TRANSLATE_NOOP("wp::Commands", "Set Exposure on 4s"),
    "Timeline/Set Exposure", 203, {}, [](const AppContext &c) {
        forSelectedCells(c, [&](wp::Layer *l, int from, int to) {
            c.doc->setExposureStep(
                l->uid, from, to == from ? c.doc->scene().frameCount - 1 : to, 4);
        });
    } })
WP_REGISTER_COMMAND(
    { "timeline.insertCell", QT_TRANSLATE_NOOP("wp::Commands", "Insert &Blank Cells"), "Timeline",
        300, keys("Ctrl+Shift+I"), [](const AppContext &c) {
            forSelectedCells(c, [&](wp::Layer *l, int from, int to) {
                c.doc->insertBlankCells(l->uid, from, to - from + 1);
            });
        } })
WP_REGISTER_COMMAND({ "timeline.removeCells", QT_TRANSLATE_NOOP("wp::Commands", "&Remove Cells"),
    "Timeline", 310, keys("Ctrl+Shift+Del"), [](const AppContext &c) {
        forSelectedCells(c, [&](wp::Layer *l, int from, int to) {
            c.doc->removeCells(l->uid, from, to - from + 1);
        });
    } })
WP_REGISTER_COMMAND({ "timeline.clearCells", QT_TRANSLATE_NOOP("wp::Commands", "&Clear Cells"),
    "Timeline", 320, {}, [](const AppContext &c) {
        forSelectedCells(
            c, [&](wp::Layer *l, int from, int to) { c.doc->clearCells(l->uid, from, to); });
    } })
WP_REGISTER_COMMAND({ "timeline.cycle", QT_TRANSLATE_NOOP("wp::Commands", "Create C&ycle..."),
    "Timeline", 400, keys("Ctrl+/"), [](const AppContext &c) {
        const wp::CellSelection sel = c.doc->effectiveCellSelection();
        bool ok = false;
        const int times = QInputDialog::getInt(c.window, QObject::tr("Create Cycle"),
            QObject::tr("Repeat the selected cells this many times:"), 2, 1, 100, 1, &ok);
        if (!ok)
            return;
        c.doc->beginMacro(QObject::tr("Create Cycle"));
        for (wp::Uid uid : sel.layers)
            c.doc->createCycle(uid, sel.from, sel.to, times, false);
        c.doc->endMacro();
    } })
WP_REGISTER_COMMAND(
    { "timeline.pingPong", QT_TRANSLATE_NOOP("wp::Commands", "Create Ping-Pong Cycle"), "Timeline",
        410, {}, [](const AppContext &c) {
            const wp::CellSelection sel = c.doc->effectiveCellSelection();
            c.doc->beginMacro(QObject::tr("Create Cycle"));
            for (wp::Uid uid : sel.layers)
                c.doc->createCycle(uid, sel.from, sel.to, 1, true);
            c.doc->endMacro();
        } })

// ---- Layer ------------------------------------------------------------------
WP_REGISTER_COMMAND(
    { "layer.newDrawing", QT_TRANSLATE_NOOP("wp::Commands", "New &Drawing Layer"), "Layer", 100,
        keys("Ctrl+R"), [](const AppContext &c) { c.doc->addLayer(wp::LayerType::Drawing); }, {},
        {}, "actions/layer-add" })
WP_REGISTER_COMMAND(
    { "layer.newPeg", QT_TRANSLATE_NOOP("wp::Commands", "New &Peg"), "Layer", 110, keys("Ctrl+P"),
        [](const AppContext &c) {
            // A new peg becomes the parent of the current layer.
            wp::Layer *cur = c.doc->currentLayer();
            c.doc->beginMacro(QObject::tr("New Peg"));
            wp::Layer *peg = c.doc->addLayer(wp::LayerType::Peg);
            if (cur && peg && cur != peg)
                c.doc->moveLayer(cur->uid, peg->uid, 0);
            c.doc->endMacro();
            if (peg)
                c.doc->setCurrentLayer(peg->uid);
        },
        {}, {}, "actions/peg" })
WP_REGISTER_COMMAND({ "layer.newGroup", QT_TRANSLATE_NOOP("wp::Commands", "New &Group"), "Layer",
    120, keys("Ctrl+G"), [](const AppContext &c) { c.doc->addLayer(wp::LayerType::Group); } })
WP_REGISTER_COMMAND({ "layer.duplicate", QT_TRANSLATE_NOOP("wp::Commands", "D&uplicate Layer"),
    "Layer", 200, {}, [](const AppContext &c) { c.doc->duplicateLayer(c.doc->currentLayerUid()); },
    [](const AppContext &c) { return c.doc->currentLayer() != nullptr; } })
WP_REGISTER_COMMAND({ "layer.delete", QT_TRANSLATE_NOOP("wp::Commands", "De&lete Layer"), "Layer",
    210, {}, [](const AppContext &c) { c.doc->removeLayer(c.doc->currentLayerUid()); },
    [](const AppContext &c) { return c.doc->currentLayer() != nullptr; }, {}, "actions/delete" })
WP_REGISTER_COMMAND({ "layer.moveUp", QT_TRANSLATE_NOOP("wp::Commands", "Move Layer &Up"), "Layer",
    300, keys("Alt+Up"), [](const AppContext &c) { moveLayerBy(c, -1); } })
WP_REGISTER_COMMAND({ "layer.moveDown", QT_TRANSLATE_NOOP("wp::Commands", "Move Layer Do&wn"),
    "Layer", 310, keys("Alt+Down"), [](const AppContext &c) { moveLayerBy(c, 1); } })
WP_REGISTER_COMMAND({ "layer.toggleVisible", QT_TRANSLATE_NOOP("wp::Commands", "Show / Hide Layer"),
    "Layer", 400, keys("A"), [](const AppContext &c) {
        if (wp::Layer *l = c.doc->currentLayer())
            c.doc->modifyLayer(l->uid, QObject::tr("Toggle Visibility"),
                [](wp::Layer &x) { x.visible = !x.visible; });
    } })
WP_REGISTER_COMMAND({ "layer.toggleLock", QT_TRANSLATE_NOOP("wp::Commands", "Lock / Unlock Layer"),
    "Layer", 410, keys("Ctrl+Alt+L"), [](const AppContext &c) {
        if (wp::Layer *l = c.doc->currentLayer())
            c.doc->modifyLayer(
                l->uid, QObject::tr("Toggle Lock"), [](wp::Layer &x) { x.locked = !x.locked; });
    } })
WP_REGISTER_COMMAND(
    { "layer.effectBlur", QT_TRANSLATE_NOOP("wp::Commands", "Blur"), "Layer/Add Effect", 500, {},
        [](const AppContext &c) { addEffect(c, wp::LayerEffect::Type::Blur); } })
WP_REGISTER_COMMAND(
    { "layer.effectGlow", QT_TRANSLATE_NOOP("wp::Commands", "Glow"), "Layer/Add Effect", 501, {},
        [](const AppContext &c) { addEffect(c, wp::LayerEffect::Type::Glow); } })
WP_REGISTER_COMMAND(
    { "layer.effectShadow", QT_TRANSLATE_NOOP("wp::Commands", "Drop Shadow"), "Layer/Add Effect",
        502, {}, [](const AppContext &c) { addEffect(c, wp::LayerEffect::Type::DropShadow); } })
WP_REGISTER_COMMAND(
    { "layer.effectColor", QT_TRANSLATE_NOOP("wp::Commands", "Colour Adjust"), "Layer/Add Effect",
        503, {}, [](const AppContext &c) { addEffect(c, wp::LayerEffect::Type::ColorAdjust); } })
WP_REGISTER_COMMAND(
    { "layer.effectTint", QT_TRANSLATE_NOOP("wp::Commands", "Tint"), "Layer/Add Effect", 504, {},
        [](const AppContext &c) { addEffect(c, wp::LayerEffect::Type::Tint); } })

WP_REGISTER_COMMAND({ "layer.effectLiquidShapes", QT_TRANSLATE_NOOP("wp::Commands", "Liquid Shapes"),
    "Layer/Add Effect", 505, {}, [](const AppContext &c) {
        addEffect(c, wp::LayerEffect::Type::LiquidShapes);
    } })

// ---- Help -------------------------------------------------------------------
WP_REGISTER_COMMAND({ "help.about", QT_TRANSLATE_NOOP("wp::Commands", "&About WiderPro"), "Help",
    900, {}, [](const AppContext &c) {
        QMessageBox::about(c.window, QObject::tr("About WiderPro"),
            QObject::tr("<h3>WiderPro %1</h3>"
                        "<p>2D animation for Windows, macOS and Linux.</p>"
                        "<p>Built with Qt %2.</p>"
                        "<p><a href=\"%3\">%3</a></p>")
                .arg(QStringLiteral(WIDERPRO_VERSION), QString::fromLatin1(qVersion()),
                    QStringLiteral(WIDERPRO_HOMEPAGE)));
    } })
WP_REGISTER_COMMAND({ "help.aboutQt", QT_TRANSLATE_NOOP("wp::Commands", "About &Qt"), "Help", 910,
    {}, [](const AppContext &) { QApplication::aboutQt(); } })
