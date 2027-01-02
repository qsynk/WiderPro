#pragma once

#include "core/Layer.h"

#include <QUndoCommand>

#include <functional>
#include <memory>

namespace wp {

class Document;

// Merge ids for QUndoCommand::id(). Commands merge only when the id and the
// merge key match (e.g. dragging one slider produces one undo step).
enum CommandId {
    CmdLayerProps = 1001,
    CmdTransform,
    CmdPalette,
    CmdCamera,
    CmdGuides,
    CmdExposure,
    CmdTimesheet,
    CmdFlags,
    CmdCameraState,
    CmdNodes,
};

// Stores a before/after copy of some state and re-applies it on undo/redo.
template <typename T> class SnapshotCommand : public QUndoCommand {
public:
    using Apply = std::function<void(const T &)>;

    SnapshotCommand(const QString &text, T before, T after, Apply apply, int mergeId = -1,
        QString mergeKey = {})
        : QUndoCommand(text)
        , m_before(std::move(before))
        , m_after(std::move(after))
        , m_apply(std::move(apply))
        , m_mergeId(mergeId)
        , m_mergeKey(std::move(mergeKey))
    {
    }

    void redo() override { m_apply(m_after); }
    void undo() override { m_apply(m_before); }
    int id() const override { return m_mergeKey.isEmpty() ? -1 : m_mergeId; }
    bool mergeWith(const QUndoCommand *other) override
    {
        auto *o = dynamic_cast<const SnapshotCommand<T> *>(other);
        if (!o || o->m_mergeKey != m_mergeKey)
            return false;
        m_after = o->m_after;
        return true;
    }

private:
    T m_before;
    T m_after;
    Apply m_apply;
    int m_mergeId;
    QString m_mergeKey;
};

// Layer properties that modifyLayer() snapshots (everything except drawings,
// exposure and children).
struct LayerProps {
    QString name;
    bool visible = true;
    bool locked = false;
    bool shy = false;
    QColor tagColor;
    BlendMode blend = BlendMode::Normal;
    LayerTransform transform;
    QVector<LayerEffect> effects;
    GeneratorSettings generator;
    SymbolInstance instance;
    std::array<ArtMode, kArtLayerCount> artMode {};
    QVector<SubLayerDef> subLayers;
    QMap<int, QString> cellNotes;
    QVector<InbetweenChart> charts;
    LayerType type = LayerType::Drawing;
    std::optional<LayerMask> mask;
    bool clipToBelow = false;
    bool lockAlpha = false;
    bool reference = false;
    bool draft = false;
    QColor tint;
    double tintAmount = 0.5;
    bool followLength = false;
    bool selectionStore = false;
    bool selectionOutside = false;
    std::optional<CorrectionInfo> correction;
    QString fileSource;
    QString fileDrawing;
    double fileScale = 1.0; // Stage resolution relative to the linked source
    CelPlayback playback;
    bool monochrome = false;
    bool wrapAround = false;
    int wrapTileWidth = 0;
    int wrapTileHeight = 0;
    QJsonObject comic;

    static LayerProps from(const Layer &l);
    void applyTo(Layer &l) const;
};

class AddLayerCommand : public QUndoCommand {
public:
    AddLayerCommand(
        Document *doc, std::unique_ptr<Layer> layer, Uid parent, int index, const QString &text);
    void redo() override;
    void undo() override;
    Layer *layer() const { return m_raw; }

private:
    Document *m_doc;
    std::unique_ptr<Layer> m_layer; // Owned while not in the scene
    Layer *m_raw;
    Uid m_parent;
    int m_index;
};

class RemoveLayerCommand : public QUndoCommand {
public:
    RemoveLayerCommand(Document *doc, Uid uid, const QString &text);
    void redo() override;
    void undo() override;

private:
    Document *m_doc;
    Uid m_uid;
    Uid m_parent = 0;
    int m_index = -1;
    std::unique_ptr<Layer> m_layer;
};

class MoveLayerCommand : public QUndoCommand {
public:
    MoveLayerCommand(Document *doc, Uid uid, Uid newParent, int newIndex, const QString &text);
    void redo() override;
    void undo() override;

private:
    void move(Uid toParent, int toIndex);
    Document *m_doc;
    Uid m_uid;
    Uid m_oldParent = 0;
    int m_oldIndex = -1;
    Uid m_newParent;
    int m_newIndex;
};

} // namespace wp
