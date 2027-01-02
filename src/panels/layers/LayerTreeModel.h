#pragma once

#include "core/Document.h"

#include <QAbstractItemModel>
#include <QHash>
#include <QPixmap>
#include <QPointer>
#include <QSet>
#include <QThreadPool>
#include <QTimer>

#include <memory>
#include <vector>

namespace wp {

// Item model over the scene's layer tree (front to back). It keeps its own
// lightweight node tree so a search / type filter can hide rows without
// touching the scene, and so 1000+ layers rebuild in a few milliseconds:
// when only properties changed, the rebuild keeps every QModelIndex and emits
// dataChanged instead of resetting the view.
class LayerTreeModel : public QAbstractItemModel {
    Q_OBJECT

public:
    enum Role { UidRole = Qt::UserRole + 1 };

    static const char *const kMimeType;

    explicit LayerTreeModel(Document *doc, QObject *parent = nullptr);
    ~LayerTreeModel() override;

    Document *document() const { return m_doc; }

    // Filters. Parents of matching rows are kept so the tree stays readable.
    void setSearchText(const QString &text);
    QString searchText() const { return m_search; }
    void setDrawingLayersOnly(bool on);
    bool drawingLayersOnly() const { return m_drawingOnly; }
    bool isFiltered() const { return !m_search.trimmed().isEmpty() || m_drawingOnly; }

    // Rebuilds from the scene. Returns true when the row structure changed
    // (the model was reset), false when only the data was refreshed.
    bool rebuild(bool forceReset = false);

    Layer *layerAt(const QModelIndex &index) const;
    QModelIndex indexForUid(Uid uid) const;
    // Number of rows currently in the model (all levels).
    int totalRows() const { return int(m_flat.size()); }
    // Layers in display (pre-)order.
    QVector<Layer *> layersInDisplayOrder() const;

    // Thumbnail of the layer's drawing at the current frame. Returns the last one
    // (or a null pixmap) while the new one is drawn on another thread; the view
    // is told through dataChanged. Only call this for rows that are painted.
    QPixmap thumbnail(const Layer *layer);
    // Number of thumbnails rendered so far (for tests).
    int renderedThumbnails() const { return m_rendered; }
    void renderPendingThumbnails(); // Finishes the whole queue now (tests)
    void clearPendingThumbnails() { m_pending.clear(); }
    // Size of the thumbnails, for the row size in use.
    void setThumbnailSize(const QSize &size);

    // QAbstractItemModel
    QModelIndex index(int row, int column, const QModelIndex &parent = {}) const override;
    QModelIndex parent(const QModelIndex &child) const override;
    int rowCount(const QModelIndex &parent = {}) const override;
    int columnCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    bool setData(const QModelIndex &index, const QVariant &value, int role) override;
    Qt::ItemFlags flags(const QModelIndex &index) const override;
    Qt::DropActions supportedDropActions() const override { return Qt::MoveAction; }
    Qt::DropActions supportedDragActions() const override { return Qt::MoveAction; }
    QStringList mimeTypes() const override;
    QMimeData *mimeData(const QModelIndexList &indexes) const override;
    bool canDropMimeData(const QMimeData *data, Qt::DropAction action, int row, int column,
        const QModelIndex &parent) const override;
    bool dropMimeData(const QMimeData *data, Qt::DropAction action, int row, int column,
        const QModelIndex &parent) override;

    // Moves `uid` so it ends up as child `displayRow` of `parent` (display
    // coordinates; -1 or past the end = after the last shown row of the
    // parent). Returns false when the move is invalid or a no-op. Used by drag
    // and drop.
    bool moveLayerTo(Uid uid, const QModelIndex &parent, int displayRow);

signals:
    // Something that is only painted changed (solo, frame, palette...).
    void visualChanged();

private:
    struct Node {
        Layer *layer = nullptr;
        Uid uid = 0;
        Node *parent = nullptr;
        int row = 0;
        std::vector<std::unique_ptr<Node>> kids;
    };
    struct Entry {
        Layer *layer;
        Uid parentUid;
    };
    struct Thumb {
        int rigFrame = -1;
        QString drawing;
        quint64 revision = 0;
        quint64 generation = 0;
        bool valid = false; // Rendered at least once
        bool empty = false; // Cell has no drawing
        QPixmap pixmap;
    };

    bool collect(Layer *layer, Uid parentUid, bool ancestorMatched, std::vector<Entry> &out) const;
    static QString sigOf(const Layer &l); // shy/type/name: what row membership depends on
    bool matchesSearch(const Layer *layer) const;
    void emitRowChanged(Uid uid);
    void emitChildrenChanged(Node *parent);
    void invalidateThumb(Uid uid);
    quint64 revisionOf(Uid uid) const { return m_revision.value(uid, 0); }
    void processThumbnails(); // Hands queued rows to the worker threads
    void renderThumb(Node *node);
    void storeThumb(Uid uid, const Thumb &stamp, const QImage &image);

    QPointer<Document> m_doc;
    std::unique_ptr<Node> m_root;
    std::vector<Node *> m_flat; // Pre-order
    QHash<Uid, Node *> m_byUid;
    QString m_search;
    bool m_drawingOnly = false;
    bool m_hideShy = false;
    QHash<Uid, QString> m_sig; // Filled while a filter is active

    QHash<Uid, Thumb> m_thumbs;
    QHash<Uid, quint64> m_revision;
    quint64 m_generation = 1;
    QVector<Uid> m_pending;
    QSet<Uid> m_busy; // Being drawn on another thread
    QThreadPool m_pool;
    QTimer m_thumbTimer;
    int m_rendered = 0;
    QSize m_thumbSize { 46, 30 };
};

} // namespace wp
