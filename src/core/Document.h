#pragma once

#include "core/CellOps.h"
#include "core/Scene.h"
#include "core/Selection.h"
#include "core/ViewOptions.h"

#include <QHash>
#include <QObject>
#include <QRectF>
#include <QUndoStack>

#include <functional>
#include <memory>
#include <optional>

class QTimer;

namespace wp {

// Cells selected in the Timeline/Xsheet (layers x frame range).
struct CellSelection {
    QVector<Uid> layers;
    int from = -1;
    int to = -1;
    bool isEmpty() const { return layers.isEmpty() || from < 0 || to < from; }
    bool contains(Uid layer, int frame) const
    {
        return !isEmpty() && frame >= from && frame <= to && layers.contains(layer);
    }
};

// The open animation plus editing state. Every change to the Scene goes
// through a Document method so it is undoable and the right signals fire.
//
// Convention for tools that edit drawings:
//   1. Drawing *d = doc->editableDrawing(&createdName) (creates one on an empty cell)
//   2. Drawing before = *d;  ...modify *d while previewing...
//   3. doc->commitDrawing(layerUid, d->name, before, tr("Brush Stroke"));
struct CameraState;
struct ProjectSession;

class Document : public QObject {
    Q_OBJECT

public:
    explicit Document(QObject *parent = nullptr);
    ~Document() override;

    Scene &scene() { return *m_scene; }
    const Scene &scene() const { return *m_scene; }
    // Of the project in front. Another one brings its own: follow
    // undoStateChanged() and undoIndexChanged(), not the stack's signals.
    QUndoStack *undoStack() { return m_undo.get(); }
    quint64 revision() const { return m_revision; } // Bumps on every scene change
    // Counts every undo-stack push, undo and redo and every scene change; unlike
    // QUndoStack::index() it never returns to an earlier value.
    quint64 editSerial() const { return m_editSerial + m_revision; }
    // While sceneChanged() is being emitted: the layer the change is limited
    // to (drawing edit or one layer's properties), or 0 for a wider change.
    Uid changeScope() const { return m_changeScope; }
    // Also while sceneChanged() is being emitted: the part of the stage the
    // change is limited to (a stroke being painted), or empty for anywhere.
    QRectF changeArea() const { return m_changeArea; }
    // Change generations, for caches: every change stamps the layer it was
    // scoped to (or the whole scene) with a new number from a process-wide
    // counter that never repeats, also across documents. A cache built when
    // a layer's generation was G is still valid while it is G.
    quint64 sceneGeneration() const { return m_sceneGeneration; }
    quint64 layerGeneration(Uid layer) const;

    // --- File ---------------------------------------------------------------
    QString filePath() const { return m_filePath; }
    void setFilePath(const QString &path);
    bool isModified() const { return !m_undo->isClean(); }
    void markSaved() { m_undo->setClean(); }
    // Replaces the whole scene (new / open). Clears undo history.
    void resetScene(std::unique_ptr<Scene> scene, const QString &path = {});
    // The same, but the project that was open is handed back whole.
    std::unique_ptr<ProjectSession> openBeside(std::unique_ptr<Scene> scene, const QString &path = {});
    // Brings another open project to the front and hands back the one that was.
    std::unique_ptr<ProjectSession> exchange(std::unique_ptr<ProjectSession> next);

    // --- Editing state (not undoable) --------------------------------------
    int currentFrame() const { return m_frame; }
    void setCurrentFrame(int frame);
    Layer *currentLayer() const;
    Uid currentLayerUid() const { return m_currentLayer; }
    void setCurrentLayer(Uid uid);
    ArtLayer currentArtLayer() const { return m_artLayer; }
    void setCurrentArtLayer(ArtLayer layer);
    // Sub-layer of the current layer that drawing tools edit (0 = the current
    // art layer itself). See Layer::subLayers.
    Uid currentSubLayer() const;
    void setCurrentSubLayer(Uid uid);
    // The bitmap tools paint the current layer's mask (or a per-effect filter
    // mask, G166) instead of its art (switching layers turns it off).
    bool editingMask() const;
    bool editingLayerMask() const;
    int editingEffectMask() const; // Effect index on currentLayer(), or -1
    LayerMask *activeEditedMask() const;
    void setEditingMask(bool on);
    void setEditingEffectMask(int effectIndex);
    ColorId currentColor() const { return m_color; }
    void setCurrentColor(ColorId id);
    // The second colour, kept ready behind the current one.
    ColorId secondaryColor() const { return m_secondColor; }
    void setSecondaryColor(ColorId id);
    void swapColors();
    const ViewOptions &viewOptions() const { return m_view; }
    void setViewOptions(const ViewOptions &options);
    const OnionSkinSettings &onionSkin() const { return m_onion; }
    void setOnionSkin(const OnionSkinSettings &settings);
    void setLayersExpanded(const QVector<Uid> &uids, bool expanded); // One layersChanged
    void setLayerExpanded(Uid uid, bool expanded); // Timeline tree state
    const CellSelection &cellSelection() const { return m_cells; }
    void setCellSelection(const CellSelection &selection);
    // Selected cells, or the current layer at the current frame when nothing is selected.
    CellSelection effectiveCellSelection() const;

    Layer *layer(Uid uid) const; // Includes the root
    void setRig(Uid uid, const Rig &rig, const QString &text, const QString &mergeKey = {});
    void attachJoint(Uid uid, int joint);
    // Layers chosen together in the Layers panel (not undoable).
    QVector<Uid> layerSelection() const { return m_layerSelection; }
    void setLayerSelection(const QVector<Uid> &uids) { m_layerSelection = uids; }
    // Whether solo leaves this layer in play: always when nothing is soloed.
    bool soloShows(const Layer *layer) const;
    Layer *rootLayer() const { return m_scene->root.get(); }

    // --- Selection area (raster, stage coordinates; not saved in project files) ----
    // Bitmap edits change pixels only inside it (see DrawingEdit). Changes are
    // undoable steps and emit selectionChanged().
    const SelectionMask &selection() const { return m_selection; }
    bool hasSelection() const { return !m_selection.isEmpty(); }
    void setSelection(const SelectionMask &mask, const QString &text);
    void clearSelection(const QString &text = {});

    // --- Drawings ------------------------------------------------------------
    // Drawing exposed at the current frame on the current layer (may be null).
    Drawing *currentDrawing() const;
    // Like currentDrawing(), but creates a new drawing when the cell is empty
    // and auto-create is on. Returns null when the current layer can't be
    // edited (none, not a drawing layer, locked or hidden).
    Drawing *editableDrawing(QString *errorMessage = nullptr);
    bool canEditCurrentLayer(QString *why = nullptr) const;
    // Records a drawing change made in place. `before` is the drawing before
    // the edit (nullopt if it didn't exist). The current content is "after".
    // `changed` (drawing units) and `stageArea` say where a painted edit
    // changed the pixels, so that only that is compared and repainted.
    void commitDrawing(
        Uid layer, const QString &name, const std::optional<Drawing> &before, const QString &text, const QRectF &changed = {},
        const QRectF &stageArea = {});
    // Replaces a drawing's content as one undoable step.
    void setDrawing(Uid layer, const Drawing &drawing, const QString &text);
    // New empty drawing exposed at `frame` (replacing only that cell).
    QString createDrawing(Uid layer, int frame, bool duplicateExposed = false);
    // With ViewOptions::newDrawingOnHold, a held frame gets its own empty
    // drawing, to the end of the hold. False when `frame` is not held.
    bool startDrawingOnHold(Uid layer, int frame);
    // The last frame of that hold, or -1 when nothing would be started.
    int newDrawingHoldEnd(Uid layer, int frame) const;
    void renameDrawing(Uid layer, const QString &from, const QString &to);
    void deleteDrawing(Uid layer, const QString &name); // Also clears its cells
    void setDrawingMark(Uid layer, const QString &name, DrawingMark mark);
    // Retake mark (G115), independent of the K/B/I mark. round < 0 keeps the
    // current round of a drawing that is already a retake (else 1); retake
    // false clears the flag and the round.
    void setDrawingRetake(Uid layer, const QString &name, bool retake, int round = -1);

    // --- Exposure (timing) ---------------------------------------------------
    void setExposure(Uid layer, const QVector<QString> &exposure, const QString &text);
    void exposeDrawing(Uid layer, int from, int to, const QString &name);
    void clearCells(Uid layer, int from, int to);
    void extendExposure(Uid layer, int frame); // F5: hold the previous drawing up to `frame`
    void increaseExposure(Uid layer, int frame); // "+": one more frame, ripple later cells
    void decreaseExposure(Uid layer, int frame); // "-": one less frame, ripple later cells
    void insertBlankCells(Uid layer, int at, int count);
    void removeCells(Uid layer, int at, int count); // Ripple delete
    // Re-time the drawings in [from, to] on `step`s (1s, 2s, 3s...).
    void setExposureStep(Uid layer, int from, int to, int step);
    // Repeat cells [from, to] `times` more times after `to` (cycle).
    void createCycle(Uid layer, int from, int to, int times, bool pingPong);

    // Cell operations on [from, to] of each (unlocked drawing) layer, one undo
    // step for all (G126). False when nothing changed (no undo entry then).
    bool applyCellOp(const QVector<Uid> &layers, int from, int to, CellOp op,
        const CellOpParams &params = {});
    // Fill handle: extend / shrink the pattern of cells [from, to] to `newTo`.
    bool fillCellPattern(Uid layer, int from, int to, int newTo);
    // Ripple edit of the hold at `frame`: move its last cell to `newEnd` and
    // shift every later cell of the layer (and of every other drawing layer
    // with allLayers). The scene grows when cells would be pushed past its end.
    bool rippleCel(Uid layer, int frame, int newEnd, bool allLayers = false);

    // --- Layers ---------------------------------------------------------------
    // Adds above the current layer (same parent) when parent == 0 and index < 0.
    Layer *addLayer(LayerType type, const QString &name = {}, Uid parent = 0, int index = -1);
    Layer *insertLayer(std::unique_ptr<Layer> newLayer, Uid parent, int index, const QString &text);
    void removeLayer(Uid uid);
    Layer *duplicateLayer(Uid uid);
    void moveLayer(Uid uid, Uid newParent, int newIndex);
    // Undoable change of layer properties (name, visibility, lock, tag, blend,
    // transform, effects, art modes). Not for drawings, exposure or children.
    // Consecutive calls with the same non-empty mergeKey merge into one undo step.
    void modifyLayer(Uid uid, const QString &text, const std::function<void(Layer &)> &fn,
        const QString &mergeKey = {});
    // Records a mask edit made in place (DrawingEdit on a mask): `before` is
    // the mask as it was, the layer's current mask is "after".
    void commitMask(Uid layer, const std::optional<LayerMask> &before, const QString &text);
    // Records an in-place edit of `layer->effects[effectIndex].mask` (G166).
    void commitEffectMask(
        Uid layer, int effectIndex, const std::optional<LayerMask> &before, const QString &text);

    // --- Keyframes -------------------------------------------------------------
    // Sets a transform channel at `frame`. Creates a key in animate mode or when
    // the channel is already animated; otherwise changes the static value.
    void setChannelValue(
        Uid layer, Channel channel, int frame, double value, const QString &mergeKey = {});
    void insertKeyframe(Uid layer, int frame); // F6: key all channels
    void removeKeyframes(Uid layer, int frame); // F7
    void setKeyInterpolation(Uid layer, int frame, Interpolation interp);
    void modifyTransform(Uid layer, const QString &text,
        const std::function<void(LayerTransform &)> &fn, const QString &mergeKey = {});

    // --- Scene-level -----------------------------------------------------------
    void modifyPalettes(const QString &text, const std::function<void(PaletteList &)> &fn,
        const QString &mergeKey = {});
    void modifyCamera(const QString &text, const std::function<void(LayerTransform &)> &fn,
        const QString &mergeKey = {});
    // The same for everything about the cameras: follow, cameras, cuts, shake.
    void modifyCameraState(const QString &text, const std::function<void(CameraState &)> &fn,
        const QString &mergeKey = {});
    // Ruler flags: an undoable step. The list is kept sorted by frame.
    void modifyFlags(const QString &text, const std::function<void(QVector<FrameFlag> &)> &fn,
        const QString &mergeKey = {});
    // While locked, modifyFlags() changes nothing. An undoable step.
    void setFlagsLocked(bool locked);
    // The frames that play; how one looks at the scene, so not an undo step.
    void setPlayRange(int start, int end, bool followContent);
    void modifyGuides(const QString &text, const std::function<void(QVector<Guide> &)> &fn,
        const QString &mergeKey = {});
    void setSceneSettings(
        int width, int height, double fps, int frameCount, const QColor &background);
    void setSound(const SoundTracks &tracks, const QString &text);
    void modifyTimesheet(const QString &text, const std::function<void(Timesheet &)> &fn,
        const QString &mergeKey = {});
    void setCutInfo(const CutInfo &info);
    // The shot's node graph. A drag passes a merge key and is one step.
    void modifyNodes(const QString &text, const std::function<void(NodeGraph &)> &fn,
        const QString &mergeKey = {});
    void modifyLayerSets(const QString &text, const std::function<void(QVector<LayerSet> &)> &fn);
    bool addTimeline(const QString &name, bool duplicate);
    // One that was made elsewhere, without going there. Returns its name, which
    // has a number when there is one of that name already.
    QString addTimelineScene(const QString &name, std::unique_ptr<Scene> scene);
    bool switchTimeline(const QString &name);
    bool renameTimeline(const QString &name);
    bool removeTimeline(const QString &name); // Inactive timeline only
    // --- Pages: the timelines in reading order (core/Pages.h) --------------------
    QStringList pages() const;
    int currentPage() const;
    // Leafing through pages is one undo step.
    bool goToPage(int index);
    // A new page after that one (-1: in front), and goes there.
    bool addPage(int after, bool duplicate = false);
    bool removePage(int index); // Not the last one
    bool movePage(int from, int to);
    bool renamePage(int index, const QString &name);
    // Of the edited page: more or less paper at its lower edge.
    bool setPageHeight(int height);
    void setPageNotes(const QString &notes);
    void setPageSeconds(double seconds);
    void setProjectKind(ProjectKind kind);
    // The colour model sheet of the project (undoable; an empty image removes it).
    void setColourModel(const ColourModel &model);

    // --- Sub-layers (cel layers) ----------------------------------------------
    Uid addSubLayer(
        Uid layer, const QString &name, SubLayerDef::Role role, ArtLayer anchor, ArtMode mode);
    void removeSubLayer(Uid layer, Uid subLayer);
    void modifySubLayer(Uid layer, Uid subLayer, const QString &text,
        const std::function<void(SubLayerDef &)> &fn, const QString &mergeKey = {});

    // Groups several operations into one undo step.
    void beginMacro(const QString &text) { m_undo->beginMacro(text); }
    void endMacro() { m_undo->endMacro(); }

    // --- Used by undo commands --------------------------------------------------
    void notifyDrawingChanged(Uid layer, const QString &name, const QRectF &area = {});
    void notifyExposureChanged(Uid layer);
    void notifyLayerChanged(Uid layer);
    void notifyLayersChanged();
    void notifyPaletteChanged();
    void notifyCameraChanged();
    void notifyGuidesChanged();
    void notifySceneSettingsChanged();

    // A connected client is drawing. Said for each of its steps; it counts as
    // over a few seconds after the last one.
    void noteAgentEdit();
    bool isAgentDrawing() const;

signals:
    // Something visible changed: repaint.
    void sceneChanged();
    void layersChanged(); // Tree structure or several layers changed
    void layerChanged(wp::Uid layer); // Properties/transform/keys of one layer
    void drawingChanged(wp::Uid layer, const QString &drawingName);
    void exposureChanged(wp::Uid layer);
    void paletteChanged();
    void cameraChanged();
    void guidesChanged();
    void sceneSettingsChanged();
    void marksChanged(); // Ruler flags or the play range
    void documentReset(); // Another scene is edited: another project or another page
    // Only another project. Sent first, before documentReset and the others.
    void projectReplaced();
    void projectAboutToBeReplaced(); // The old one can still be read
    void projectKindChanged();
    void pagesChanged(); // Order, names or notes, or another page is edited
    void filePathChanged(const QString &path);
    void modifiedChanged(bool modified);
    void undoIndexChanged(int index);
    void undoStateChanged(); // What can be undone and redone, and what it is called

    void currentFrameChanged(int frame);
    void currentLayerChanged(wp::Uid layer);
    void currentArtLayerChanged(wp::ArtLayer layer);
    void currentSubLayerChanged(wp::Uid subLayer);
    void editingMaskChanged(bool on);
    void timesheetChanged();
    void soundChanged();
    void layerSetsChanged();
    void nodesChanged();
    void cutInfoChanged();
    void colourModelChanged();
    void currentColorChanged(wp::ColorId color);
    void secondaryColorChanged(wp::ColorId color);
    void viewOptionsChanged();
    void onionSkinChanged();
    void cellSelectionChanged();
    void selectionChanged();
    void agentDrawingChanged();

private:
    QTimer *m_agentTimer = nullptr;
    void bump();
    void activateTimeline(const QString &name);
    bool swapTimeline(const QString &name); // Without telling anyone
    void leaveSymbolScene();
    void setPageOrder(const QStringList &order, const QString &text);
    QString freePageName() const;
    static QString pageWord(ProjectKind kind); // "Slide %1"
    void resetEditingState();
    void ensureValidCurrentLayer();
    QVector<Uid> m_layerSelection;
    void pushExposure(Uid layer, const QVector<QString> &before, const QString &text);

    std::unique_ptr<Scene> m_scene;
    std::unique_ptr<QUndoStack> m_undo;
    void followUndo();
    void dropUndo();
    std::unique_ptr<ProjectSession> takeSession();
    void startScene(std::unique_ptr<Scene> scene, const QString &path);
    QString m_filePath;
    quint64 m_revision = 1;
    friend class DrawingBatch;
    struct Batch {
        Uid layer = 0;
        QString name;
        std::optional<Drawing> before;
    };
    std::optional<Batch> m_batch;
    quint64 m_editSerial = 0;
    Uid m_changeScope = 0;
    QRectF m_changeArea;
    quint64 m_sceneGeneration = 0;
    QHash<Uid, quint64> m_layerGenerations;

    int m_frame = 0;
    Uid m_currentLayer = 0;
    ArtLayer m_artLayer = ArtLayer::Line;
    Uid m_subLayer = 0;
    bool m_editMask = false;
    int m_editEffectMask = -1;
    void syncEditMask(); // Leaves mask editing when the current layer has no mask
    ColorId m_color = 0;
    ColorId m_secondColor = freeColor(Qt::white);
    ViewOptions m_view;
    OnionSkinSettings m_onion;
    CellSelection m_cells;
    SelectionMask m_selection;
};

// While it lives, all edits of one drawing become one undo step that is pushed
// at the end. A script that draws hundreds of strokes into a cel then keeps
// one before/after pair, not one per stroke. Views still update every stroke.
class DrawingBatch {
public:
    DrawingBatch(Document &doc, Uid layer, const QString &name, const QString &text);
    ~DrawingBatch();
    DrawingBatch(const DrawingBatch &) = delete;
    DrawingBatch &operator=(const DrawingBatch &) = delete;

private:
    Document &m_doc;
    QString m_text;
};

} // namespace wp
