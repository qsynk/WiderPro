#pragma once

#include "core/Document.h"

#include <QPersistentModelIndex>
#include <QPointer>
#include <QStyledItemDelegate>
#include <QTreeView>

#include <optional>

namespace wp {

class LayerTreeModel;

enum class LayerRowSize { Small, Medium, Large };

// Where the parts of a layer row are. Painting and clicking share it.
struct LayerRow {
    QRect thumb; // Picture of the drawing, or the kind's icon
    QRect text; // Name and badges
    QRect lock, eye;
    QRect opacityBar, opacityHit;

    // `item` is the item's rectangle, right of the fold arrows.
    static LayerRow of(const QRect &item, int viewportWidth, LayerRowSize size, bool clipped);
    static int height(LayerRowSize size);
    static QSize thumbSize(LayerRowSize size);
};

// Paints a layer row: thumbnail, name, badges, opacity, lock and eye.
class LayerDelegate : public QStyledItemDelegate {
    Q_OBJECT

public:
    LayerDelegate(LayerTreeModel *model, Document *doc, QObject *parent = nullptr);

    void paint(QPainter *painter, const QStyleOptionViewItem &option,
        const QModelIndex &index) const override;
    QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const override;
    QWidget *createEditor(QWidget *parent, const QStyleOptionViewItem &option,
        const QModelIndex &index) const override;
    void setEditorData(QWidget *editor, const QModelIndex &index) const override;
    void setModelData(
        QWidget *editor, QAbstractItemModel *model, const QModelIndex &index) const override;
    void updateEditorGeometry(QWidget *editor, const QStyleOptionViewItem &option,
        const QModelIndex &index) const override;

private:
    QPointer<LayerTreeModel> m_model;
    QPointer<Document> m_doc;
};

class LayerTreeView : public QTreeView {
    Q_OBJECT

public:
    enum class Part { None, Thumb, Text, Lock, Eye, Opacity };
    // Where a dragged layer would land.
    struct Drop {
        Uid parent = 0;
        Uid before = 0; // Child of `parent` it goes in front of; 0: to the back
        QRect line; // Insert mark
        bool into = false; // Into the folder, not between rows
    };

    explicit LayerTreeView(Document *doc, QWidget *parent = nullptr);

    LayerRowSize rowSize() const { return m_size; }
    void setRowSize(LayerRowSize size);
    int hoverRow() const { return m_hover.isValid() ? m_hover.row() : -1; }
    bool isHovered(const QModelIndex &index) const { return m_hover == index; }
    // The row's parts in viewport coordinates.
    LayerRow parts(const QModelIndex &index) const;
    Part partAt(const QModelIndex &index, const QPoint &pos) const;
    Drop dropAt(const QPoint &pos) const;
    QVector<Uid> selectedUids() const;
    // What hangs at the pointer while rows are dragged: small, so that the
    // insert mark stays in sight.
    QPixmap dragChip() const;

signals:
    void eyeClicked(wp::Uid layer, bool only); // Alt: show only this one
    // The pointer went on over other eyes while held down.
    void eyeSwiped(wp::Uid layer, bool visible);
    void swipeStarted();
    void swipeFinished();
    void lockClicked(wp::Uid layer);
    void opacityDragged(wp::Uid layer, double percent, int drag);
    void moveRequested(const QVector<wp::Uid> &layers, wp::Uid parent, wp::Uid before);
    void deleteRequested();
    void cardRequested(wp::Uid layer, const QPoint &viewportPos);
    // Ctrl+click on a row's thumbnail; `mods` without Ctrl:
    // none = replace, Shift = add, Alt = subtract, Shift+Alt = intersect.
    void selectionFromLayerRequested(wp::Uid layer, Qt::KeyboardModifiers mods);

protected:
    void drawBranches(QPainter *painter, const QRect &rect, const QModelIndex &index) const override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void hideEvent(QHideEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void paintEvent(QPaintEvent *event) override;
    void startDrag(Qt::DropActions supported) override;
    void dragMoveEvent(QDragMoveEvent *event) override;
    void dragLeaveEvent(QDragLeaveEvent *event) override;
    void dropEvent(QDropEvent *event) override;
    bool event(QEvent *event) override;

private:
    const Layer *layerAt(const QModelIndex &index) const;
    void endSwipe();

    QPointer<Document> m_doc;
    QPersistentModelIndex m_hover;
    LayerRowSize m_size = LayerRowSize::Medium;
    std::optional<Drop> m_drop;
    // Press on the opacity bar: becomes a drag once the pointer moves sideways.
    Uid m_opacityLayer = 0;
    QPoint m_pressPos;
    int m_drag = 0;
    bool m_swiping = false, m_swipeVisible = false;
};

} // namespace wp
