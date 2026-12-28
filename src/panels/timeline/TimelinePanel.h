#pragma once

#include "core/Document.h"
#include "panels/PanelRegistry.h"

#include <QHash>
#include <QPoint>
#include <QPointer>
#include <QRect>
#include <QVector>
#include <QWidget>

class QLineEdit;
class QScrollBar;
class QSlider;
class QSpinBox;
class QDoubleSpinBox;
class QToolButton;

namespace wp {

class CelThumbs;
class PlaybackController;

namespace kit {
    class Card;
    class IconButton;
}

// The custom-painted layer tree + frame ruler + cell grid.
class TimelineView : public QWidget {
    Q_OBJECT

public:
    enum class DropPos { Above, Into, Below };

    TimelineView(Document *doc, PlaybackController *playback, QWidget *parent = nullptr);

    // --- Geometry / model (public for tests and the panel) ---------------------
    int rowCount() const { return int(m_rows.size()); }
    Layer *layerAtRow(int row) const;
    int rowOfLayer(Uid uid) const { return m_rowIndex.value(uid, -1); }
    int frameWidth() const { return m_frameWidth; }
    void setFrameWidth(int width);
    int treeWidth() const { return m_treeWidth; }
    QRect cellRect(int row, int frame) const; // Widget coordinates
    QPoint cellCenter(int row, int frame) const { return cellRect(row, frame).center(); }
    QPoint treeRowCenter(int row) const;
    QRect gridViewport() const;
    QRect treeViewport() const;
    int rulerHeight() const;
    int rowHeight() const { return m_rowHeight; }
    // Rows from 32 up show the drawings in the cells.
    void setRowHeight(int height);
    bool cellAt(const QPoint &pos, int *row, int *frame) const;
    void ensureFrameVisible(int frame);

    // --- Operations (all undoable through Document) -----------------------------
    bool canDrop(Uid layer, Uid target, DropPos pos) const;
    bool moveLayerTo(Uid layer, Uid target, DropPos pos);
    bool moveSelectedCells(int delta);
    bool moveKeyframe(Uid layer, int from, int to);
    void clearSelectedCells();
    void expandAll(bool expand);
    void beginRenameLayer(Uid uid);
    void beginRenameDrawing(int row, int frame);
    bool isEditing() const;
    void commitEdit();

signals:
    void frameWidthChanged(int width);

protected:
    void paintEvent(QPaintEvent *) override;
    void resizeEvent(QResizeEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override;
    void mouseDoubleClickEvent(QMouseEvent *) override;
    void wheelEvent(QWheelEvent *) override;
    void keyPressEvent(QKeyEvent *) override;
    void contextMenuEvent(QContextMenuEvent *) override;
    bool event(QEvent *) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    static constexpr int kScrollBar = 12;

    enum class Drag { None, Scrub, Select, MoveCells, MoveKey, Layer, ResizeTree, RippleEdge, FillHandle };
    enum class EditMode { None, LayerName, DrawingName };

    struct RowRects {
        QRect tag, arrow, icon, thumb, name, eye, lock;
    };

    void rebuild();
    void updateScrollRanges();
    void layoutScrollBars();
    RowRects rowRects(int row, const Layer *layer) const;
    int frameX(int frame) const;
    int frameAtX(int x) const;
    int rowAtY(int y) const;
    int clampRow(int row) const;
    int clampFrame(int frame) const;
    void selectCells(int rowA, int frameA, int rowB, int frameB);
    bool keyHit(int row, int frame, const QPoint &pos) const;
    void resolveDrop(const QPoint &pos);
    // Fill handle at the bottom right of the cell selection (G126); empty rect
    // when there is nothing to extend.
    QRect fillHandleRect() const;
    // The hold whose right edge is at `pos` on a drawing layer: its layer and a
    // frame inside it (G187); false when `pos` is not on an edge.
    bool rippleEdgeAt(const QPoint &pos, Uid *layer, int *frame) const;
    void showCellMenu(const QPoint &globalPos, int row, int frame);
    void showTreeMenu(const QPoint &globalPos, int row);
    void startEdit(EditMode mode, const QRect &rect, const QString &text);
    void endEdit(bool commit);
    void updateRow(Uid uid);
    void cancelInteraction();

    void paintTree(QPainter &p) const;
    void paintGrid(QPainter &p) const;
    void paintRuler(QPainter &p) const;
    void paintCel(QPainter &p, const Layer *l, const QString &name, int from, int to, int y) const;

    QPointer<Document> m_doc;
    QPointer<PlaybackController> m_playback;
    QVector<Layer *> m_rows;
    QHash<Uid, bool> m_shy; // Shy flags seen by the last rebuild (hide-shy only)
    bool m_hideShyApplied = false; // ViewOptions::hideShyLayers used by the last rebuild
    QHash<Uid, int> m_rowIndex;
    QScrollBar *m_vbar;
    QScrollBar *m_hbar;
    QLineEdit *m_editor;
    EditMode m_editMode = EditMode::None;
    Uid m_editLayer = 0;
    QString m_editDrawing;

    int m_frameWidth = 16;
    int m_treeWidth = 232;
    int m_rowHeight = 36;
    CelThumbs *m_thumbs;
    int m_hoverRow = -1;

    Drag m_drag = Drag::None;
    QPoint m_pressPos;
    int m_anchorRow = -1;
    int m_anchorFrame = -1;
    int m_pressFrame = 0;
    int m_dragDelta = 0;
    Uid m_rippleLayer = 0;
    int m_rippleFrame = 0; // A frame inside the hold being resized
    int m_rippleEnd = 0; // Last frame of the hold while dragging
    int m_fillTo = 0; // Last frame of the fill while dragging
    Uid m_dragLayer = 0;
    bool m_layerDragActive = false;
    Uid m_dropTarget = 0;
    DropPos m_dropPos = DropPos::Below;
    bool m_dropValid = false;
    Uid m_keyLayer = 0;
    int m_keyFrom = 0;
};

// The timeline: layers and frames, and one row of buttons below them.
class TimelinePanel : public QWidget {
    Q_OBJECT

public:
    TimelinePanel(const AppContext &ctx, QWidget *parent = nullptr);
    TimelineView *view() const { return m_view; }
    // "1  0+00 / 6+00": frame, its time, the length.
    QString timeText() const;
    // Frame, length and speed in a card.
    void openTime();

private:
    QWidget *makeBar();
    kit::IconButton *button(const char *command, const QString &iconName, const QString &tip);
    void refreshPlaying();
    void refresh();

    QPointer<Document> m_doc;
    QPointer<PlaybackController> m_playback;
    TimelineView *m_view;
    kit::IconButton *m_play = nullptr, *m_loop = nullptr, *m_autoKey = nullptr;
    QToolButton *m_time = nullptr;
    QSlider *m_zoom = nullptr;
    QPointer<kit::Card> m_card;
};

} // namespace wp
