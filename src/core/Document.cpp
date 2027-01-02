#include "core/rig/Rig.h"
#include "core/UndoCost.h"
#include "core/Document.h"

#include "core/ProjectSession.h"

#include "core/Commands.h"
#include "core/Symbols.h"
#include "core/DrawingDelta.h"

#include <QTimer>
#include <QCoreApplication>

#include <atomic>
#include <functional>
#include <utility>

namespace wp {

namespace {

    // Change generations come from one counter so they never repeat.
    quint64 nextGeneration()
    {
        static std::atomic<quint64> counter { 0 };
        return ++counter;
    }

    struct SceneSettings {
        int width = 0, height = 0;
        double fps = 24;
        int frameCount = 1;
        QColor background;
        std::map<Uid, QVector<QString>> exposures; // To restore cells cut by shortening
    };

} // namespace

Document::Document(QObject *parent)
    : QObject(parent)
    , m_scene(Scene::createDefault())
{
    m_sceneGeneration = nextGeneration();
    followUndo();
    ensureValidCurrentLayer();
    if (!m_scene->palettes.isEmpty() && !m_scene->palettes.palettes[0].swatches.isEmpty())
        m_color = m_scene->palettes.palettes[0].swatches[0].id;
}

Document::~Document()
{
    // Commands may reference the scene; clear them first.
    dropUndo();
}

// Makes a stack where there is none, and passes on what the stack in front says.
void Document::followUndo()
{
    if (!m_undo) {
        m_undo = std::make_unique<QUndoStack>();
        m_undo->setUndoLimit(500);
    }
    QUndoStack *stack = m_undo.get();
    connect(stack, &QUndoStack::indexChanged, this, [this](int index) {
        ++m_editSerial;
        emit undoIndexChanged(index);
    });
    connect(stack, &QUndoStack::cleanChanged, this,
        [this](bool clean) { emit modifiedChanged(!clean); });
    for (auto changed : { &QUndoStack::canUndoChanged, &QUndoStack::canRedoChanged })
        connect(stack, changed, this, &Document::undoStateChanged);
    for (auto changed : { &QUndoStack::undoTextChanged, &QUndoStack::redoTextChanged })
        connect(stack, changed, this, &Document::undoStateChanged);
}

void Document::dropUndo()
{
    m_undo->disconnect(this);
    m_undo.reset();
}

quint64 Document::layerGeneration(Uid layer) const
{
    return std::max(m_sceneGeneration, m_layerGenerations.value(layer, 0));
}

void Document::bump()
{
    ++m_revision;
    // What the camera follows may have moved, and with it the layers at a depth.
    if (m_scene->rig.anyFollow()) {
        m_scene->rig.touch();
        if (camera::hasDepth(*m_scene))
            m_changeScope = 0;
    }
    if (m_changeScope)
        m_layerGenerations.insert(m_changeScope, nextGeneration());
    else
        m_sceneGeneration = nextGeneration();
    emit sceneChanged();
}

void Document::noteAgentEdit()
{
    const bool was = isAgentDrawing();
    if (!m_agentTimer) {
        m_agentTimer = new QTimer(this);
        m_agentTimer->setSingleShot(true);
        m_agentTimer->setInterval(3000);
        connect(m_agentTimer, &QTimer::timeout, this, &Document::agentDrawingChanged);
    }
    m_agentTimer->start();
    if (!was)
        emit agentDrawingChanged();
}

bool Document::isAgentDrawing() const
{
    return m_agentTimer && m_agentTimer->isActive();
}

void Document::setFilePath(const QString &path)
{
    if (m_filePath == path)
        return;
    m_filePath = path;
    emit filePathChanged(path);
}

void Document::resetScene(std::unique_ptr<Scene> scene, const QString &path)
{
    emit projectAboutToBeReplaced();
    m_batch.reset();
    m_undo->clear();
    startScene(std::move(scene), path);
}

std::unique_ptr<ProjectSession> Document::openBeside(std::unique_ptr<Scene> scene, const QString &path)
{
    emit projectAboutToBeReplaced();
    auto before = takeSession();
    followUndo();
    startScene(std::move(scene), path);
    emit undoStateChanged();
    emit undoIndexChanged(0);
    return before;
}

void Document::startScene(std::unique_ptr<Scene> scene, const QString &path)
{
    m_scene = std::move(scene);
    // Saved while a symbol was open: the project opens on its first page.
    if (m_scene->symbol)
        leaveSymbolScene();
    symbols::link(*m_scene);
    if (m_scene->kind != ProjectKind::Animation && m_scene->otherTimelines.empty()
        && m_scene->timelineName == QLatin1String("Timeline 1"))
        m_scene->timelineName = pageWord(m_scene->kind).arg(1);
    setFilePath(path);
    m_undo->setClean();
    emit projectReplaced();
    resetEditingState();
    emit projectKindChanged();
    emit pagesChanged();
}

std::unique_ptr<ProjectSession> Document::takeSession()
{
    auto out = std::make_unique<ProjectSession>();
    m_batch.reset();
    m_undo->disconnect(this);
    out->undo = std::move(m_undo);
    out->scene = std::move(m_scene);
    out->path = m_filePath;
    out->frame = m_frame;
    out->layer = m_currentLayer;
    out->artLayer = m_artLayer;
    out->subLayer = m_subLayer;
    out->layerSelection = std::exchange(m_layerSelection, {});
    out->cellsFrom = m_cells.from;
    out->cellsTo = m_cells.to;
    out->cellLayers = m_cells.layers;
    out->selection = m_selection;
    out->colour = m_color;
    out->second = m_secondColor;
    out->soloLayer = m_view.soloLayer;
    out->soloAlso = m_view.soloAlso;
    out->previousCut = m_onion.previousCut;
    out->nextCut = m_onion.nextCut;
    return out;
}

std::unique_ptr<ProjectSession> Document::exchange(std::unique_ptr<ProjectSession> next)
{
    Q_ASSERT(next && next->scene && next->undo);
    emit projectAboutToBeReplaced();
    auto before = takeSession();
    m_scene = std::move(next->scene);
    m_undo = std::move(next->undo);
    followUndo();
    setFilePath(next->path);
    emit projectReplaced();

    // As resetEditingState(), but one comes back to where one was.
    const bool hadEditMask = m_editMask || m_editEffectMask >= 0;
    m_editMask = false;
    m_editEffectMask = -1;
    m_frame = std::clamp(next->frame, 0, std::max(0, m_scene->frameCount - 1));
    m_currentLayer = next->layer;
    ensureValidCurrentLayer();
    m_artLayer = next->artLayer;
    m_subLayer = next->subLayer;
    m_layerSelection = next->layerSelection;
    m_cells = { next->cellLayers, next->cellsFrom, next->cellsTo };
    m_selection = next->selection;
    m_color = next->colour;
    m_secondColor = next->second;
    m_view.soloLayer = next->soloLayer;
    m_view.soloAlso = next->soloAlso;
    m_onion.previousCut = next->previousCut;
    m_onion.nextCut = next->nextCut;
    ++m_revision;
    ++m_editSerial;
    m_layerGenerations.clear();
    m_sceneGeneration = nextGeneration();
    emit onionSkinChanged();
    emit documentReset();
    if (hadEditMask)
        emit editingMaskChanged(false);
    emit layersChanged();
    emit paletteChanged();
    emit sceneSettingsChanged();
    emit currentFrameChanged(m_frame);
    emit currentLayerChanged(m_currentLayer);
    emit currentArtLayerChanged(m_artLayer);
    emit currentSubLayerChanged(m_subLayer);
    emit currentColorChanged(m_color);
    emit secondaryColorChanged(m_secondColor);
    emit cellSelectionChanged();
    emit sceneChanged();
    emit selectionChanged();
    emit projectKindChanged();
    emit pagesChanged();
    emit undoIndexChanged(m_undo->index());
    emit undoStateChanged();
    emit modifiedChanged(isModified());
    return before;
}

bool Document::soloShows(const Layer *layer) const
{
    bool any = false;
    for (qsizetype i = -1; i < m_view.soloAlso.size(); ++i) {
        const Layer *solo = m_scene->findLayer(i < 0 ? m_view.soloLayer : m_view.soloAlso[i]);
        if (solo && solo->soloIncludes(layer))
            return true;
        any = any || solo;
    }
    return !any;
}

void Document::resetEditingState()
{
    m_view.soloLayer = 0;
    m_view.soloAlso.clear();
    m_onion.previousCut = {};
    m_onion.nextCut = {};
    emit onionSkinChanged();
    m_subLayer = 0;
    m_scene->setFrameCount(m_scene->frameCount);
    if (m_scene->palettes.isEmpty())
        m_scene->palettes.palettes.push_back(Palette::createDefault());
    m_frame = 0;
    m_currentLayer = 0;
    const bool hadEditMask = m_editMask || m_editEffectMask >= 0;
    m_editMask = false;
    m_editEffectMask = -1;
    m_cells = CellSelection();
    const bool hadSelection = !m_selection.isEmpty();
    m_selection = SelectionMask();
    ensureValidCurrentLayer();
    m_color = 0;
    if (!m_scene->palettes.palettes[0].swatches.isEmpty())
        m_color = m_scene->palettes.palettes[0].swatches[0].id;
    ++m_revision;
    m_layerGenerations.clear();
    m_sceneGeneration = nextGeneration();
    emit documentReset();
    if (hadEditMask)
        emit editingMaskChanged(false);
    emit layersChanged();
    emit paletteChanged();
    emit sceneSettingsChanged();
    emit currentFrameChanged(m_frame);
    emit currentLayerChanged(m_currentLayer);
    emit currentColorChanged(m_color);
    emit sceneChanged();
    if (hadSelection)
        emit selectionChanged();
}

// ---------------------------------------------------------------------------
// Editing state

void Document::setCurrentFrame(int frame)
{
    frame = std::clamp(frame, 0, std::max(0, m_scene->frameCount - 1));
    if (frame == m_frame)
        return;
    m_frame = frame;
    emit currentFrameChanged(frame);
}

Layer *Document::currentLayer() const
{
    return m_scene->findLayer(m_currentLayer);
}

void Document::setCurrentLayer(Uid uid)
{
    if (uid == m_currentLayer || !m_scene->findLayer(uid))
        return;
    m_currentLayer = uid;
    // A sub-layer belongs to one layer: leave it behind when the layer changes.
    if (m_subLayer != 0) {
        m_subLayer = 0;
        emit currentSubLayerChanged(0);
    }
    if (m_editMask || m_editEffectMask >= 0) {
        m_editMask = false;
        m_editEffectMask = -1;
        emit editingMaskChanged(false);
    }
    emit currentLayerChanged(uid);
}

bool Document::editingLayerMask() const
{
    const Layer *l = currentLayer();
    return m_editMask && l && l->mask;
}

int Document::editingEffectMask() const
{
    const Layer *l = currentLayer();
    if (m_editEffectMask >= 0 && l && m_editEffectMask < l->effects.size()
        && l->effects[m_editEffectMask].mask)
        return m_editEffectMask;
    return -1;
}

bool Document::editingMask() const
{
    return editingLayerMask() || editingEffectMask() >= 0;
}

LayerMask *Document::activeEditedMask() const
{
    Layer *l = currentLayer();
    if (!l)
        return nullptr;
    const int ei = editingEffectMask();
    if (ei >= 0)
        return &*l->effects[ei].mask;
    if (m_editMask && l->mask)
        return &*l->mask;
    return nullptr;
}

void Document::setEditingMask(bool on)
{
    const Layer *l = currentLayer();
    const bool was = editingMask();
    if (!on) {
        if (!m_editMask && m_editEffectMask < 0)
            return;
        m_editMask = false;
        m_editEffectMask = -1;
        if (was)
            emit editingMaskChanged(false);
        emit sceneChanged();
        return;
    }
    const bool next = l && l->mask;
    if (next == m_editMask && m_editEffectMask < 0)
        return;
    m_editMask = next;
    m_editEffectMask = -1;
    if (editingMask() != was || next)
        emit editingMaskChanged(editingMask());
    emit sceneChanged(); // The canvas shows the mask while it is edited
}

void Document::setEditingEffectMask(int effectIndex)
{
    const Layer *l = currentLayer();
    const bool valid = l && effectIndex >= 0 && effectIndex < l->effects.size()
        && l->effects[effectIndex].mask;
    const int target = valid ? effectIndex : -1;
    const bool was = editingMask();
    if (m_editEffectMask == target && !m_editMask)
        return;
    m_editMask = false;
    m_editEffectMask = target;
    const bool now = editingMask();
    if (now != was || target >= 0)
        emit editingMaskChanged(now);
    emit sceneChanged();
}

void Document::syncEditMask()
{
    const Layer *l = currentLayer();
    bool changed = false;
    if (m_editMask && !(l && l->mask)) {
        m_editMask = false;
        changed = true;
    }
    if (m_editEffectMask >= 0
        && !(l && m_editEffectMask < l->effects.size() && l->effects[m_editEffectMask].mask)) {
        m_editEffectMask = -1;
        changed = true;
    }
    if (changed)
        emit editingMaskChanged(editingMask());
}

void Document::ensureValidCurrentLayer()
{
    if (m_scene->findLayer(m_currentLayer)) {
        syncEditMask();
        return;
    }
    if (m_editMask || m_editEffectMask >= 0) {
        m_editMask = false;
        m_editEffectMask = -1;
        emit editingMaskChanged(false);
    }
    const QVector<Layer *> layers = m_scene->layersInOrder();
    m_currentLayer = layers.isEmpty() ? 0 : layers.first()->uid;
    for (Layer *l : layers) {
        if (l->isDrawingLayer()) {
            m_currentLayer = l->uid;
            break;
        }
    }
    emit currentLayerChanged(m_currentLayer);
}

void Document::setCurrentArtLayer(ArtLayer layer)
{
    // Choosing the art layer that is already current still leaves a sub-layer.
    if (layer == m_artLayer && m_subLayer == 0)
        return;
    const bool artChanged = layer != m_artLayer;
    const bool hadSub = m_subLayer != 0;
    m_artLayer = layer;
    m_subLayer = 0;
    if (artChanged)
        emit currentArtLayerChanged(layer);
    if (hadSub)
        emit currentSubLayerChanged(0);
    emit sceneChanged();
}

Uid Document::currentSubLayer() const
{
    Layer *l = currentLayer();
    return l && l->subLayer(m_subLayer) ? m_subLayer : 0;
}

void Document::setCurrentSubLayer(Uid uid)
{
    if (uid == m_subLayer)
        return;
    m_subLayer = uid;
    emit currentSubLayerChanged(uid);
    emit sceneChanged();
}

void Document::setCurrentColor(ColorId id)
{
    if (id == m_color)
        return;
    m_color = id;
    emit currentColorChanged(id);
}

void Document::setSecondaryColor(ColorId id)
{
    if (id == m_secondColor)
        return;
    m_secondColor = id;
    emit secondaryColorChanged(id);
}

void Document::swapColors()
{
    const ColorId first = m_color;
    setCurrentColor(m_secondColor);
    setSecondaryColor(first);
}

void Document::setViewOptions(const ViewOptions &options)
{
    m_view = options;
    emit viewOptionsChanged();
    emit sceneChanged();
}

void Document::setOnionSkin(const OnionSkinSettings &settings)
{
    m_onion = settings;
    emit onionSkinChanged();
    emit sceneChanged();
}

void Document::setLayerExpanded(Uid uid, bool expanded)
{
    if (Layer *l = m_scene->findLayer(uid); l && l->expanded != expanded) {
        l->expanded = expanded;
        emit layersChanged();
    }
}

void Document::setLayersExpanded(const QVector<Uid> &uids, bool expanded)
{
    bool changed = false;
    for (Uid uid : uids)
        if (Layer *l = m_scene->findLayer(uid); l && l->expanded != expanded) {
            l->expanded = expanded;
            changed = true;
        }
    if (changed)
        emit layersChanged();
}

void Document::setCellSelection(const CellSelection &selection)
{
    m_cells = selection;
    emit cellSelectionChanged();
}

CellSelection Document::effectiveCellSelection() const
{
    if (!m_cells.isEmpty())
        return m_cells;
    CellSelection s;
    if (m_currentLayer)
        s.layers << m_currentLayer;
    s.from = s.to = m_frame;
    return s;
}

Layer *Document::layer(Uid uid) const
{
    if (uid == m_scene->root->uid)
        return m_scene->root.get();
    return m_scene->findLayer(uid);
}

// ---------------------------------------------------------------------------
// Notifications (also used by undo commands)

void Document::notifyDrawingChanged(Uid layer, const QString &name, const QRectF &area)
{
    m_changeScope = layer;
    m_changeArea = area;
    bump();
    m_changeScope = 0;
    m_changeArea = {};
    emit drawingChanged(layer, name);
}

void Document::notifyExposureChanged(Uid layer)
{
    m_changeScope = layer; // Only this layer's content changes
    bump();
    m_changeScope = 0;
    emit exposureChanged(layer);
}

void Document::notifyLayerChanged(Uid layer)
{
    m_changeScope = layer;
    bump();
    m_changeScope = 0;
    syncEditMask(); // An undo/redo may have removed the mask being edited
    emit layerChanged(layer);
}

void Document::notifyLayersChanged()
{
    ensureValidCurrentLayer();
    bump();
    emit layersChanged();
}

void Document::notifyPaletteChanged()
{
    bump();
    emit paletteChanged();
}

void Document::notifyCameraChanged()
{
    bump();
    emit cameraChanged();
}

void Document::notifyGuidesChanged()
{
    bump();
    emit guidesChanged();
}

void Document::notifySceneSettingsChanged()
{
    if (m_frame >= m_scene->frameCount)
        setCurrentFrame(m_scene->frameCount - 1);
    bump();
    emit sceneSettingsChanged();
    emit layersChanged();
}

// ---------------------------------------------------------------------------
// Drawings

Drawing *Document::currentDrawing() const
{
    Layer *l = currentLayer();
    if (!l || !l->isDrawingLayer())
        return nullptr;
    return l->drawingAt(m_frame);
}

bool Document::canEditCurrentLayer(QString *why) const
{
    Layer *l = currentLayer();
    auto fail = [&](const QString &msg) {
        if (why)
            *why = msg;
        return false;
    };
    if (!l)
        return fail(tr("Select a layer first."));
    // A mask can be edited on any layer type (Group, Peg, Generator, Adjustment).
    if (l->type == LayerType::Instance && !editingMask())
        return fail(tr("This is a symbol. Double click it to draw in it."));
    if (!l->isDrawingLayer() && !editingMask())
        return fail(tr("The current layer is not a drawing layer."));
    if (!editingMask() && l->isDrawingLayer() && l->playback.mode != CelPlayback::Mode::Normal)
        return fail(tr("Set Cel Playback to Normal before editing the source drawings."));
    if (l->isEffectivelyLocked())
        return fail(tr("The current layer is locked."));
    if (!l->isEffectivelyVisible())
        return fail(tr("The current layer is hidden."));
    return true;
}

Drawing *Document::editableDrawing(QString *errorMessage)
{
    if (!canEditCurrentLayer(errorMessage))
        return nullptr;
    Layer *l = currentLayer();
    if (!l->isDrawingLayer()) {
        if (errorMessage)
            *errorMessage = tr("The current layer is not a drawing layer.");
        return nullptr;
    }
    startDrawingOnHold(l->uid, m_frame);
    if (Drawing *d = l->drawingAt(m_frame))
        return d;
    if (!m_view.autoCreateDrawing) {
        if (errorMessage)
            *errorMessage = tr("There is no drawing in this cell.");
        return nullptr;
    }
    const QString name = createDrawing(l->uid, m_frame);
    return l->findDrawing(name);
}

void Document::setSelection(const SelectionMask &mask, const QString &text)
{
    const SelectionMask after = mask.trimmed();
    if (after.isEmpty() && m_selection.isEmpty())
        return;
    auto apply = [this](const SelectionMask &state) {
        m_selection = state;
        emit selectionChanged();
    };
    m_undo->push(new SnapshotCommand<SelectionMask>(
        text.isEmpty() ? tr("Selection") : text, m_selection, after, apply));
}

void Document::clearSelection(const QString &text)
{
    setSelection(SelectionMask(), text.isEmpty() ? tr("Deselect") : text);
}

namespace {
// Redoes or undoes one drawing. The first redo comes from push(), when the
// scene already holds the result.
class DrawingCommand : public QUndoCommand, public UndoCost {
public:
    using Apply = std::function<void(const DrawingDelta &, bool redo)>;
    DrawingCommand(const QString &text, DrawingDelta delta, Apply apply)
        : QUndoCommand(text)
        , m_delta(std::move(delta))
        , m_apply(std::move(apply))
    {
    }
    void redo() override { m_apply(m_delta, true); }
    void undo() override { m_apply(m_delta, false); }
    qint64 undoBytes() const override { return m_delta.imageBytes(); }

private:
    DrawingDelta m_delta;
    Apply m_apply;
};
} // namespace

void Document::commitDrawing(
    Uid layerUid, const QString &name, const std::optional<Drawing> &before, const QString &text,
    const QRectF &changed, const QRectF &stageArea)
{
    Layer *l = m_scene->findLayer(layerUid);
    if (!l)
        return;
    if (m_batch && m_batch->layer == layerUid && m_batch->name == name) {
        notifyDrawingChanged(layerUid, name);
        return;
    }
    std::optional<Drawing> after;
    if (const Drawing *d = l->findDrawing(name))
        after = *d;

    history::record(*m_scene, layerUid, name, before, after);

    const auto apply = [this, layerUid, name, stageArea, first = true](
                           const DrawingDelta &delta, bool redo) mutable {
        Layer *layer = m_scene->findLayer(layerUid);
        if (!layer)
            return;
        // push() redoes at once, and the scene already holds that result.
        const bool push = std::exchange(first, false);
        if (!push) {
            const Drawing *current = layer->findDrawing(name);
            if (auto state = redo ? delta.after(current) : delta.before(current))
                layer->drawings[name] = std::move(*state);
            else
                layer->drawings.erase(name);
        }
        notifyDrawingChanged(layerUid, name, push ? stageArea : QRectF());
    };
    m_undo->push(new DrawingCommand(text, DrawingDelta(before, std::move(after), changed), apply));
}

DrawingBatch::DrawingBatch(Document &doc, Uid layer, const QString &name, const QString &text)
    : m_doc(doc)
    , m_text(text)
{
    if (doc.m_batch)
        return; // Already inside one
    Document::Batch batch { layer, name, {} };
    if (const Layer *l = doc.layer(layer))
        if (const Drawing *d = l->findDrawing(name))
            batch.before = *d;
    if (batch.before)
        doc.m_batch = std::move(batch);
}

DrawingBatch::~DrawingBatch()
{
    if (!m_doc.m_batch)
        return;
    const Document::Batch batch = *std::exchange(m_doc.m_batch, std::nullopt);
    const Layer *l = m_doc.layer(batch.layer);
    const Drawing *now = l ? l->findDrawing(batch.name) : nullptr;
    if (now && !sameArtwork(*batch.before, *now))
        m_doc.commitDrawing(batch.layer, batch.name, batch.before, m_text);
}

void Document::setDrawing(Uid layerUid, const Drawing &drawing, const QString &text)
{
    Layer *l = m_scene->findLayer(layerUid);
    if (!l)
        return;
    std::optional<Drawing> before;
    if (const Drawing *d = l->findDrawing(drawing.name))
        before = *d;
    l->drawings[drawing.name] = drawing;
    commitDrawing(layerUid, drawing.name, before, text);
}

static int lastUsedFrame(const QVector<QString> &exp);

int Document::newDrawingHoldEnd(Uid layerUid, int frame) const
{
    const Layer *l = m_scene->findLayer(layerUid);
    if (!m_view.newDrawingOnHold || !l || !l->isDrawingLayer() || l->isEffectivelyLocked()
        || frame <= 0 || frame >= l->exposure.size() || l->exposure[frame].isEmpty()
        || l->exposure[frame - 1] != l->exposure[frame])
        return -1;
    return l->exposureStart(frame) + l->exposureLength(frame) - 1;
}

bool Document::startDrawingOnHold(Uid layerUid, int frame)
{
    const int end = newDrawingHoldEnd(layerUid, frame);
    if (end < 0)
        return false;
    const Layer *l = m_scene->findLayer(layerUid);
    Drawing d;
    d.name = l->nextDrawingName();
    beginMacro(tr("New Drawing"));
    setDrawing(layerUid, d, tr("New Drawing"));
    exposeDrawing(layerUid, frame, end, d.name);
    endMacro();
    return true;
}

QString Document::createDrawing(Uid layerUid, int frame, bool duplicateExposed)
{
    Layer *l = m_scene->findLayer(layerUid);
    if (!l || !l->isDrawingLayer() || frame < 0 || frame >= m_scene->frameCount)
        return {};
    const QString name = l->nextDrawingName();
    Drawing d;
    if (duplicateExposed) {
        if (const Drawing *src = l->drawingAt(frame))
            d = *src;
    }
    d.name = name;
    beginMacro(duplicateExposed ? tr("Duplicate Drawing") : tr("New Drawing"));
    if (!m_view.overwriteCells && !l->exposure[frame].isEmpty()) {
        // Insert the new cell instead of overwriting the one that is there.
        QVector<QString> exp = l->exposure;
        exp.insert(frame, QString());
        const int used = lastUsedFrame(exp) + 1;
        if (used > m_scene->frameCount)
            setSceneSettings(m_scene->width, m_scene->height, m_scene->fps, used,
                m_scene->backgroundColor);
        setExposure(layerUid, exp, tr("Insert Cell"));
    }
    setDrawing(layerUid, d, tr("New Drawing"));
    int to = frame;
    const QVector<QString> &cells = l->exposure;
    while (to + 1 < std::min(frame + m_view.newDrawingLength, int(cells.size()))
        && cells[to + 1].isEmpty())
        ++to;
    exposeDrawing(layerUid, frame, to, name);
    endMacro();
    return name;
}

void Document::renameDrawing(Uid layerUid, const QString &oldName, const QString &newName)
{
    // Arguments can refer to a live link, exposure or drawing we are about to change.
    const QString from = oldName;
    const QString to = newName;
    Layer *l = m_scene->findLayer(layerUid);
    if (!l || from == to || to.isEmpty() || !l->findDrawing(from) || l->findDrawing(to))
        return;
    beginMacro(tr("Rename Drawing"));
    if (l->fileDrawing == from)
        modifyLayer(layerUid, tr("Rename Linked Drawing"), [to](Layer &x) { x.fileDrawing = to; });
    Drawing renamed = *l->findDrawing(from);
    renamed.name = to;
    setDrawing(layerUid, renamed, tr("Rename Drawing"));
    QVector<QString> exp = l->exposure;
    for (QString &cell : exp)
        if (cell == from)
            cell = to;
    setExposure(layerUid, exp, tr("Rename Drawing"));
    const std::optional<Drawing> before = *l->findDrawing(from);
    l->drawings.erase(from);
    commitDrawing(layerUid, from, before, tr("Rename Drawing"));
    // Its earlier states go along, and come back with undo.
    m_undo->push(new SnapshotCommand<QString>(tr("Rename Drawing"), from, to,
        [this, layerUid, from, to](const QString &name) {
            m_scene->history.rename(layerUid, name == to ? from : to, name);
        }));
    endMacro();
}

void Document::deleteDrawing(Uid layerUid, const QString &drawingName)
{
    const QString name = drawingName;
    Layer *l = m_scene->findLayer(layerUid);
    if (!l || !l->findDrawing(name))
        return;
    beginMacro(tr("Delete Drawing"));
    if (l->fileDrawing == name)
        modifyLayer(layerUid, tr("Remove File Link"), [](Layer &x) {
            x.fileDrawing.clear();
            x.fileSource.clear();
        });
    QVector<QString> exp = l->exposure;
    for (QString &cell : exp)
        if (cell == name)
            cell.clear();
    setExposure(layerUid, exp, tr("Delete Drawing"));
    const std::optional<Drawing> before = *l->findDrawing(name);
    l->drawings.erase(name);
    commitDrawing(layerUid, name, before, tr("Delete Drawing"));
    endMacro();
}

void Document::setDrawingMark(Uid layerUid, const QString &name, DrawingMark mark)
{
    Layer *l = m_scene->findLayer(layerUid);
    Drawing *d = l ? l->findDrawing(name) : nullptr;
    if (!d || d->mark == mark)
        return;
    const std::optional<Drawing> before = *d;
    d->mark = mark;
    commitDrawing(layerUid, name, before, tr("Mark Drawing"));
}

void Document::setDrawingRetake(Uid layerUid, const QString &name, bool retake, int round)
{
    Layer *l = m_scene->findLayer(layerUid);
    Drawing *d = l ? l->findDrawing(name) : nullptr;
    if (!d)
        return;
    const int newRound = retake ? std::max(1, round < 0 ? (d->retake ? d->retakeRound : 1) : round) : 0;
    if (d->retake == retake && d->retakeRound == newRound)
        return;
    const std::optional<Drawing> before = *d;
    d->retake = retake;
    d->retakeRound = newRound;
    commitDrawing(layerUid, name, before, retake ? tr("Mark Retake") : tr("Clear Retake"));
}

// ---------------------------------------------------------------------------
// Exposure

void Document::pushExposure(Uid layerUid, const QVector<QString> &before, const QString &text)
{
    Layer *l = m_scene->findLayer(layerUid);
    if (!l || l->exposure == before)
        return;
    auto apply = [this, layerUid](const QVector<QString> &state) {
        if (Layer *layer = m_scene->findLayer(layerUid)) {
            layer->exposure = state;
            layer->exposure.resize(m_scene->frameCount);
            notifyExposureChanged(layerUid);
        }
    };
    m_undo->push(new SnapshotCommand<QVector<QString>>(text, before, l->exposure, apply));
}

void Document::setExposure(Uid layerUid, const QVector<QString> &exposure, const QString &text)
{
    Layer *l = m_scene->findLayer(layerUid);
    if (!l || !l->isDrawingLayer())
        return;
    const QVector<QString> before = l->exposure;
    l->exposure = exposure;
    l->exposure.resize(m_scene->frameCount);
    pushExposure(layerUid, before, text);
}

void Document::exposeDrawing(Uid layerUid, int from, int to, const QString &name)
{
    Layer *l = m_scene->findLayer(layerUid);
    if (!l)
        return;
    QVector<QString> exp = l->exposure;
    from = std::max(0, from);
    to = std::min(int(exp.size()) - 1, to);
    for (int f = from; f <= to; ++f)
        exp[f] = name;
    setExposure(layerUid, exp, tr("Expose Drawing"));
}

void Document::clearCells(Uid layerUid, int from, int to)
{
    exposeDrawing(layerUid, from, to, QString());
}

void Document::extendExposure(Uid layerUid, int frame)
{
    Layer *l = m_scene->findLayer(layerUid);
    if (!l || frame < 0 || frame >= l->exposure.size())
        return;
    int src = frame;
    while (src >= 0 && l->exposure[src].isEmpty())
        --src;
    if (src < 0)
        return;
    QVector<QString> exp = l->exposure;
    for (int f = src + 1; f <= frame; ++f)
        exp[f] = exp[src];
    setExposure(layerUid, exp, tr("Extend Exposure"));
}

void Document::increaseExposure(Uid layerUid, int frame)
{
    Layer *l = m_scene->findLayer(layerUid);
    if (!l || frame < 0 || frame >= l->exposure.size() || l->exposure[frame].isEmpty())
        return;
    QVector<QString> exp = l->exposure;
    const int end = l->exposureStart(frame) + l->exposureLength(frame) - 1;
    exp.insert(end + 1, exp[frame]);
    exp.resize(m_scene->frameCount);
    setExposure(layerUid, exp, tr("Increase Exposure"));
}

void Document::decreaseExposure(Uid layerUid, int frame)
{
    Layer *l = m_scene->findLayer(layerUid);
    if (!l || frame < 0 || frame >= l->exposure.size() || l->exposure[frame].isEmpty())
        return;
    if (l->exposureLength(frame) <= 1)
        return;
    QVector<QString> exp = l->exposure;
    const int end = l->exposureStart(frame) + l->exposureLength(frame) - 1;
    exp.remove(end);
    exp.resize(m_scene->frameCount);
    setExposure(layerUid, exp, tr("Decrease Exposure"));
}

void Document::insertBlankCells(Uid layerUid, int at, int count)
{
    Layer *l = m_scene->findLayer(layerUid);
    if (!l || at < 0 || count <= 0)
        return;
    QVector<QString> exp = l->exposure;
    at = std::min(at, int(exp.size()));
    exp.insert(at, count, QString());
    exp.resize(m_scene->frameCount);
    setExposure(layerUid, exp, tr("Insert Cells"));
}

void Document::removeCells(Uid layerUid, int at, int count)
{
    Layer *l = m_scene->findLayer(layerUid);
    if (!l || at < 0 || count <= 0 || at >= l->exposure.size())
        return;
    QVector<QString> exp = l->exposure;
    exp.remove(at, std::min(count, int(exp.size()) - at));
    exp.resize(m_scene->frameCount);
    setExposure(layerUid, exp, tr("Remove Cells"));
}

void Document::setExposureStep(Uid layerUid, int from, int to, int step)
{
    Layer *l = m_scene->findLayer(layerUid);
    if (!l || step < 1)
        return;
    from = std::max(0, from);
    to = std::min(int(l->exposure.size()) - 1, to);
    if (from > to)
        return;
    // Sequence of distinct drawings in the range, then lay them out every `step` frames.
    QStringList seq;
    for (int f = from; f <= to; ++f)
        if (!l->exposure[f].isEmpty() && (f == from || l->exposure[f] != l->exposure[f - 1]))
            seq << l->exposure[f];
    if (seq.isEmpty())
        return;
    QVector<QString> exp = l->exposure;
    for (int f = from; f <= to; ++f)
        exp[f].clear();
    int f = from;
    for (const QString &name : seq) {
        for (int i = 0; i < step && f < exp.size(); ++i)
            exp[f++] = name;
    }
    setExposure(layerUid, exp, tr("Set Exposure"));
}

void Document::createCycle(Uid layerUid, int from, int to, int times, bool pingPong)
{
    Layer *l = m_scene->findLayer(layerUid);
    if (!l || times < 1 || from < 0 || to < from || to >= l->exposure.size())
        return;
    QVector<QString> block = l->exposure.mid(from, to - from + 1);
    QVector<QString> exp = l->exposure;
    int f = to + 1;
    for (int t = 0; t < times; ++t) {
        QVector<QString> seg = block;
        if (pingPong && (t % 2 == 0)) {
            std::reverse(seg.begin(), seg.end());
            if (!seg.isEmpty())
                seg.removeFirst(); // Don't repeat the turning drawing
        }
        for (const QString &cell : seg) {
            if (f >= exp.size())
                break;
            exp[f++] = cell;
        }
    }
    setExposure(layerUid, exp, tr("Create Cycle"));
}

// Pushes new exposures for several layers as one undo step (no entry when
// none changed). Grows the scene first when a layer needs more frames.
static int lastUsedFrame(const QVector<QString> &exp)
{
    for (int i = int(exp.size()) - 1; i >= 0; --i)
        if (!exp[i].isEmpty())
            return i;
    return -1;
}

bool Document::applyCellOp(
    const QVector<Uid> &layers, int from, int to, CellOp op, const CellOpParams &params)
{
    QVector<std::pair<Uid, QVector<QString>>> changes;
    for (Uid uid : layers) {
        const Layer *l = m_scene->findLayer(uid);
        if (!l || !l->isDrawingLayer() || l->isEffectivelyLocked())
            continue;
        QVector<QString> next = wp::applyCellOp(l->exposure, from, to, op, params);
        if (next != l->exposure)
            changes.push_back({ uid, next });
    }
    if (changes.isEmpty())
        return false;
    static const char *const names[] = { QT_TR_NOOP("Reverse Cells"), QT_TR_NOOP("Random Cells"),
        QT_TR_NOOP("Autoexpose"), QT_TR_NOOP("Roll Up"), QT_TR_NOOP("Roll Down"),
        QT_TR_NOOP("Each"), QT_TR_NOOP("Reset Step") };
    const QString text = tr(names[int(op)]);
    if (changes.size() > 1)
        beginMacro(text);
    for (const auto &c : changes)
        setExposure(c.first, c.second, text);
    if (changes.size() > 1)
        endMacro();
    return true;
}

bool Document::fillCellPattern(Uid layerUid, int from, int to, int newTo)
{
    Layer *l = m_scene->findLayer(layerUid);
    if (!l || !l->isDrawingLayer() || l->isEffectivelyLocked())
        return false;
    const QVector<QString> next = wp::fillCellPattern(l->exposure, from, to, newTo,
        [l](const QString &name) { return l->findDrawing(name) != nullptr; });
    if (next == l->exposure)
        return false;
    setExposure(layerUid, next, tr("Fill Cells"));
    return true;
}

bool Document::rippleCel(Uid layerUid, int frame, int newEnd, bool allLayers)
{
    Layer *l = m_scene->findLayer(layerUid);
    if (!l || !l->isDrawingLayer() || l->isEffectivelyLocked() || frame < 0
        || frame >= l->exposure.size() || l->exposure[frame].isEmpty())
        return false;
    const int start = l->exposureStart(frame);
    const int end = start + l->exposureLength(frame) - 1;
    newEnd = std::max(newEnd, start);
    if (newEnd == end)
        return false;
    QVector<std::pair<Uid, QVector<QString>>> changes;
    changes.push_back({ layerUid, wp::rippleHold(l->exposure, frame, newEnd) });
    if (allLayers) {
        for (Layer *o : m_scene->layersInOrder()) {
            if (o == l || !o->isDrawingLayer() || o->isEffectivelyLocked())
                continue;
            QVector<QString> exp = o->exposure;
            if (newEnd > end) {
                const int at = std::min(end + 1, int(exp.size()));
                // Do not split a hold that spans the insertion point: extend it.
                QString fill;
                if (at > 0 && at < exp.size() && !exp[at].isEmpty() && exp[at] == exp[at - 1])
                    fill = exp[at];
                exp.insert(at, newEnd - end, fill);
            } else {
                // Drop only blank cells from the vacated range; never delete exposures.
                for (int i = std::min(end, int(exp.size()) - 1); i > newEnd; --i)
                    if (exp[i].isEmpty())
                        exp.remove(i);
            }
            if (exp != o->exposure)
                changes.push_back({ o->uid, exp });
        }
    }
    int needed = 0;
    for (const auto &c : changes)
        needed = std::max(needed, lastUsedFrame(c.second) + 1);
    const QString text = tr("Ripple Exposure");
    const bool grow = needed > m_scene->frameCount;
    const bool macro = grow || changes.size() > 1;
    if (macro)
        beginMacro(text);
    if (grow)
        setSceneSettings(m_scene->width, m_scene->height, m_scene->fps, needed,
            m_scene->backgroundColor);
    for (const auto &c : changes)
        setExposure(c.first, c.second, text);
    if (macro)
        endMacro();
    return true;
}

// ---------------------------------------------------------------------------
// Layers

Layer *Document::addLayer(LayerType type, const QString &name, Uid parentUid, int index)
{
    QString base = name;
    if (base.isEmpty()) {
        switch (type) {
        case LayerType::Drawing:
            base = tr("Drawing");
            break;
        case LayerType::Peg:
            base = tr("Peg");
            break;
        case LayerType::Group:
            base = tr("Group");
            break;
        case LayerType::Adjustment:
            base = tr("Adjustment");
            break;
        case LayerType::Generator:
            base = tr("Generator");
            break;
        case LayerType::Instance:
            base = tr("Symbol");
            break;
        }
    }
    auto layer = std::make_unique<Layer>(type, m_scene->uniqueLayerName(base));
    // New folders retain the original direct-to-parent drawing behaviour.
    if (type == LayerType::Group)
        layer->blend = BlendMode::PassThrough;
    if (parentUid == 0) {
        // Above the current layer, in the same parent.
        Layer *cur = currentLayer();
        if (cur && cur->parent) {
            parentUid = cur->parent->uid;
            if (index < 0)
                index = cur->indexInParent();
        } else {
            parentUid = m_scene->root->uid;
            if (index < 0)
                index = 0;
        }
    }
    return insertLayer(std::move(layer), parentUid, index, tr("Add Layer"));
}

Layer *Document::insertLayer(
    std::unique_ptr<Layer> newLayer, Uid parentUid, int index, const QString &text)
{
    if (!layer(parentUid))
        parentUid = m_scene->root->uid;
    // Children are stored front to back, so the layers clipped to a base sit just
    // before it. A layer that is not itself clipped must not land between a base
    // and its clipped layers (it would become their base): go above the group.
    if (const Layer *parent = layer(parentUid); parent && index > 0 && !newLayer->clipToBelow) {
        index = std::min(index, int(parent->children.size()));
        while (index > 0 && parent->children[size_t(index - 1)]->clipToBelow)
            --index;
    }
    auto *cmd = new AddLayerCommand(this, std::move(newLayer), parentUid, index, text);
    m_undo->push(cmd);
    return cmd->layer();
}

void Document::removeLayer(Uid uid)
{
    Layer *l = m_scene->findLayer(uid);
    if (!l)
        return;
    // Pick a neighbour to become current afterwards.
    Uid next = 0;
    if (l->parent) {
        const int idx = l->indexInParent();
        if (idx + 1 < int(l->parent->children.size()))
            next = l->parent->children[size_t(idx + 1)]->uid;
        else if (idx > 0)
            next = l->parent->children[size_t(idx - 1)]->uid;
        else if (l->parent != m_scene->root.get())
            next = l->parent->uid;
    }
    m_undo->push(new RemoveLayerCommand(this, uid, tr("Delete Layer")));
    if (next)
        setCurrentLayer(next);
    ensureValidCurrentLayer();
}

Layer *Document::duplicateLayer(Uid uid)
{
    Layer *l = m_scene->findLayer(uid);
    if (!l || !l->parent)
        return nullptr;
    std::unique_ptr<Layer> copy = l->clone(true);
    copy->name = m_scene->uniqueLayerName(l->name);
    return insertLayer(std::move(copy), l->parent->uid, l->indexInParent(), tr("Duplicate Layer"));
}

void Document::moveLayer(Uid uid, Uid newParent, int newIndex)
{
    Layer *l = m_scene->findLayer(uid);
    Layer *target = layer(newParent);
    if (!l || !target || l == target || l->isAncestorOf(target) || !target->isContainer())
        return;
    m_undo->push(new MoveLayerCommand(this, uid, newParent, newIndex, tr("Move Layer")));
}

void Document::modifyLayer(
    Uid uid, const QString &text, const std::function<void(Layer &)> &fn, const QString &mergeKey)
{
    Layer *l = m_scene->findLayer(uid);
    if (!l)
        return;
    const LayerProps before = LayerProps::from(*l);
    fn(*l);
    const LayerProps after = LayerProps::from(*l);
    auto apply = [this, uid](const LayerProps &state) {
        if (Layer *layer = m_scene->findLayer(uid)) {
            state.applyTo(*layer);
            notifyLayerChanged(uid);
        }
    };
    const QString key = mergeKey.isEmpty() ? QString() : mergeKey + QString::number(uid);
    m_undo->push(new SnapshotCommand<LayerProps>(text, before, after, apply, CmdLayerProps, key));
}

void Document::commitMask(Uid uid, const std::optional<LayerMask> &before, const QString &text)
{
    Layer *l = m_scene->findLayer(uid);
    if (!l)
        return;
    auto apply = [this, uid](const std::optional<LayerMask> &state) {
        if (Layer *layer = m_scene->findLayer(uid)) {
            layer->mask = state;
            notifyLayerChanged(uid);
        }
    };
    m_undo->push(new SnapshotCommand<std::optional<LayerMask>>(text, before, l->mask, apply));
}

void Document::commitEffectMask(
    Uid uid, int effectIndex, const std::optional<LayerMask> &before, const QString &text)
{
    Layer *l = m_scene->findLayer(uid);
    if (!l || effectIndex < 0 || effectIndex >= l->effects.size())
        return;
    auto apply = [this, uid, effectIndex](const std::optional<LayerMask> &state) {
        if (Layer *layer = m_scene->findLayer(uid);
            layer && effectIndex >= 0 && effectIndex < layer->effects.size()) {
            layer->effects[effectIndex].mask = state;
            notifyLayerChanged(uid);
        }
    };
    m_undo->push(new SnapshotCommand<std::optional<LayerMask>>(
        text, before, l->effects[effectIndex].mask, apply));
}

// ---------------------------------------------------------------------------
// Keyframes

void Document::modifyTransform(Uid uid, const QString &text,
    const std::function<void(LayerTransform &)> &fn, const QString &mergeKey)
{
    Layer *l = m_scene->findLayer(uid);
    if (!l)
        return;
    const LayerTransform before = l->transform;
    fn(l->transform);
    auto apply = [this, uid](const LayerTransform &state) {
        if (Layer *layer = m_scene->findLayer(uid)) {
            layer->transform = state;
            notifyLayerChanged(uid);
        }
    };
    const QString key = mergeKey.isEmpty() ? QString() : mergeKey + QString::number(uid);
    m_undo->push(
        new SnapshotCommand<LayerTransform>(text, before, l->transform, apply, CmdTransform, key));
}

void Document::setChannelValue(
    Uid uid, Channel channel, int frame, double value, const QString &mergeKey)
{
    const bool animate = m_view.animateMode;
    modifyTransform(
        uid, tr("Change %1").arg(channelName(channel)),
        [&](LayerTransform &t) {
            AnimatedValue &v = t.channel(channel);
            v.setValue(frame, value, animate || v.isAnimated());
        },
        mergeKey);
}

void Document::insertKeyframe(Uid uid, int frame)
{
    modifyTransform(uid, tr("Insert Keyframe"), [&](LayerTransform &t) { t.keyAll(frame); });
}

void Document::removeKeyframes(Uid uid, int frame)
{
    Layer *l = m_scene->findLayer(uid);
    if (l && l->rig && l->rig->frames().contains(frame)) {
        Rig r = *l->rig;
        for (auto &joint : r.joints)
            joint.keys.removeKeysAt(frame);
        beginMacro(tr("Delete Keyframe"));
        setRig(uid, r, tr("Delete Keyframe"));
        if (l->transform.hasKeyAt(frame))
            modifyTransform(uid, tr("Delete Keyframe"), [&](LayerTransform &t) { t.removeKeysAt(frame); });
        endMacro();
        return;
    }
    if (!l || !l->transform.hasKeyAt(frame))
        return;
    modifyTransform(uid, tr("Delete Keyframe"), [&](LayerTransform &t) { t.removeKeysAt(frame); });
}

void Document::setKeyInterpolation(Uid uid, int frame, Interpolation interp)
{
    modifyTransform(uid, tr("Set Keyframe Interpolation"),
        [&](LayerTransform &t) { t.setInterpolationAt(frame, interp); });
}

// ---------------------------------------------------------------------------
// Scene-level

void Document::modifyPalettes(
    const QString &text, const std::function<void(PaletteList &)> &fn, const QString &mergeKey)
{
    const PaletteList before = m_scene->palettes;
    fn(m_scene->palettes);
    auto apply = [this](const PaletteList &state) {
        m_scene->palettes = state;
        notifyPaletteChanged();
    };
    m_undo->push(new SnapshotCommand<PaletteList>(
        text, before, m_scene->palettes, apply, CmdPalette, mergeKey));
}

void Document::modifyCamera(
    const QString &text, const std::function<void(LayerTransform &)> &fn, const QString &mergeKey)
{
    const LayerTransform before = m_scene->camera;
    fn(m_scene->camera);
    auto apply = [this](const LayerTransform &state) {
        m_scene->camera = state;
        notifyCameraChanged();
    };
    m_undo->push(new SnapshotCommand<LayerTransform>(
        text, before, m_scene->camera, apply, CmdCamera, mergeKey));
}

void Document::setFlagsLocked(bool locked)
{
    if (m_scene->marks.locked == locked)
        return;
    m_undo->push(new SnapshotCommand<bool>(locked ? tr("Lock Flags") : tr("Unlock Flags"), !locked, locked,
        [this](bool on) {
            m_scene->marks.locked = on;
            ++m_revision;
            emit marksChanged();
        }));
}

void Document::modifyFlags(const QString &text,
    const std::function<void(QVector<FrameFlag> &)> &fn, const QString &mergeKey)
{
    if (m_scene->marks.locked)
        return;
    const QVector<FrameFlag> before = m_scene->marks.flags;
    QVector<FrameFlag> after = before;
    fn(after);
    std::stable_sort(after.begin(), after.end(),
        [](const FrameFlag &a, const FrameFlag &b) { return a.frame < b.frame; });
    if (after == before)
        return;
    auto apply = [this](const QVector<FrameFlag> &state) {
        m_scene->marks.flags = state;
        ++m_revision;
        emit marksChanged();
    };
    m_undo->push(new SnapshotCommand<QVector<FrameFlag>>(
        text, before, after, apply, CmdFlags, mergeKey));
}

void Document::setPlayRange(int start, int end, bool followContent)
{
    TimelineMarks &m = m_scene->marks;
    if (m.playStart == start && m.playEnd == end && m.followContent == followContent)
        return;
    m.playStart = start;
    m.playEnd = end;
    m.followContent = followContent;
    // Not an undo step, but it is saved with the scene.
    m_undo->resetClean();
    emit marksChanged();
}

void Document::modifyGuides(
    const QString &text, const std::function<void(QVector<Guide> &)> &fn, const QString &mergeKey)
{
    const QVector<Guide> before = m_scene->guides;
    fn(m_scene->guides);
    auto apply = [this](const QVector<Guide> &state) {
        m_scene->guides = state;
        notifyGuidesChanged();
    };
    m_undo->push(new SnapshotCommand<QVector<Guide>>(
        text, before, m_scene->guides, apply, CmdGuides, mergeKey));
}

void Document::setSceneSettings(
    int width, int height, double fps, int frameCount, const QColor &background)
{
    auto capture = [this]() {
        SceneSettings s;
        s.width = m_scene->width;
        s.height = m_scene->height;
        s.fps = m_scene->fps;
        s.frameCount = m_scene->frameCount;
        s.background = m_scene->backgroundColor;
        for (Layer *l : m_scene->layersInOrder())
            s.exposures[l->uid] = l->exposure;
        return s;
    };
    const SceneSettings before = capture();
    if (m_scene->cut.lengthLocked)
        frameCount = m_scene->frameCount;
    m_scene->width = std::max(16, width);
    m_scene->height = std::max(16, height);
    m_scene->fps = std::clamp(fps, 1.0, 120.0);
    m_scene->backgroundColor = background;
    m_scene->setFrameCount(frameCount);
    const SceneSettings after = capture();

    auto apply = [this](const SceneSettings &s) {
        m_scene->width = s.width;
        m_scene->height = s.height;
        m_scene->fps = s.fps;
        m_scene->backgroundColor = s.background;
        m_scene->frameCount = s.frameCount;
        for (Layer *l : m_scene->layersInOrder()) {
            auto it = s.exposures.find(l->uid);
            if (it != s.exposures.end())
                l->exposure = it->second;
            l->exposure.resize(s.frameCount);
        }
        notifySceneSettingsChanged();
    };
    m_undo->push(new SnapshotCommand<SceneSettings>(tr("Scene Settings"), before, after, apply));
}

// ---------------------------------------------------------------------------
// Timesheet, cut info, sub-layers

void Document::modifyTimesheet(
    const QString &text, const std::function<void(Timesheet &)> &fn, const QString &mergeKey)
{
    const Timesheet before = m_scene->timesheet;
    fn(m_scene->timesheet);
    auto apply = [this](const Timesheet &state) {
        m_scene->timesheet = state;
        bump();
        emit timesheetChanged();
    };
    m_undo->push(new SnapshotCommand<Timesheet>(
        text, before, m_scene->timesheet, apply, CmdTimesheet, mergeKey));
}

void Document::modifyNodes(
    const QString &text, const std::function<void(NodeGraph &)> &fn, const QString &mergeKey)
{
    const NodeGraph before = m_scene->nodes;
    NodeGraph after = before;
    fn(after);
    auto apply = [this](const NodeGraph &state) {
        m_scene->nodes = state;
        // Not a change of the whole scene: the layers' cached pictures stay
        // good. No layer has this number.
        m_changeScope = ~Uid(0);
        bump();
        m_changeScope = 0;
        emit nodesChanged();
    };
    m_undo->push(new SnapshotCommand<NodeGraph>(text, before, after, apply, CmdNodes, mergeKey));
}

void Document::modifyLayerSets(
    const QString &text, const std::function<void(QVector<LayerSet> &)> &fn)
{
    const QVector<LayerSet> before = m_scene->layerSets;
    QVector<LayerSet> after = before;
    fn(after);
    if (after == before)
        return;
    auto apply = [this](const QVector<LayerSet> &state) {
        m_scene->layerSets = state;
        bump();
        emit layerSetsChanged();
    };
    m_undo->push(new SnapshotCommand<QVector<LayerSet>>(text, before, after, apply));
}

void Document::setCutInfo(const CutInfo &info)
{
    const CutInfo before = m_scene->cut;
    m_scene->cut = info;
    auto apply = [this](const CutInfo &state) {
        m_scene->cut = state;
        bump();
        emit cutInfoChanged();
    };
    m_undo->push(new SnapshotCommand<CutInfo>(tr("Cut Information"), before, info, apply));
}

void Document::setColourModel(const ColourModel &model)
{
    const ColourModel before = m_scene->colourModel;
    m_scene->colourModel = model;
    auto apply = [this](const ColourModel &state) {
        m_scene->colourModel = state;
        bump();
        emit colourModelChanged();
    };
    m_undo->push(new SnapshotCommand<ColourModel>(
        model.isEmpty() ? tr("Remove Colour Model") : tr("Set Colour Model"), before, model, apply));
}

Uid Document::addSubLayer(
    Uid layerUid, const QString &name, SubLayerDef::Role role, ArtLayer anchor, ArtMode mode)
{
    Layer *l = m_scene->findLayer(layerUid);
    if (!l || !l->isDrawingLayer())
        return 0;
    SubLayerDef def;
    def.uid = newUid();
    def.name = name;
    def.role = role;
    def.anchor = anchor;
    def.mode = mode;
    modifyLayer(
        layerUid, tr("Add Sub-Layer"), [&](Layer &layer) { layer.subLayers.push_back(def); });
    return def.uid;
}

void Document::removeSubLayer(Uid layerUid, Uid subLayer)
{
    Layer *l = m_scene->findLayer(layerUid);
    if (!l || !l->subLayer(subLayer))
        return;
    // Drawings keep the content (not rendered); undo brings the sub-layer back intact.
    modifyLayer(layerUid, tr("Delete Sub-Layer"), [&](Layer &layer) {
        layer.subLayers.erase(std::remove_if(layer.subLayers.begin(), layer.subLayers.end(),
                                  [&](const SubLayerDef &d) { return d.uid == subLayer; }),
            layer.subLayers.end());
    });
    if (m_subLayer == subLayer)
        setCurrentSubLayer(0);
}

void Document::modifySubLayer(Uid layerUid, Uid subLayer, const QString &text,
    const std::function<void(SubLayerDef &)> &fn, const QString &mergeKey)
{
    Layer *l = m_scene->findLayer(layerUid);
    if (!l || !l->subLayer(subLayer))
        return;
    modifyLayer(
        layerUid, text,
        [&](Layer &layer) {
            if (SubLayerDef *d = layer.subLayer(subLayer))
                fn(*d);
        },
        mergeKey);
}

} // namespace wp
