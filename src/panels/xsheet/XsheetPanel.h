#pragma once

#include "core/Types.h"
#include "panels/PanelRegistry.h"

#include <QAbstractScrollArea>
#include <QPointer>

class QLineEdit;

namespace wp {

class Document;
class CelThumbs;
class Layer;

// Vertical exposure sheet: one column per drawing layer, one row per frame.
class XsheetPanel : public QAbstractScrollArea {
    Q_OBJECT

public:
    XsheetPanel(const AppContext &ctx, QWidget *parent = nullptr);

    static constexpr int kColumnWidth = 84;
    static constexpr int kRowHeight = 20;
    static constexpr int kHeaderHeight = 26;
    static constexpr int kFrameColumnWidth = 38;

    // Viewport position of the middle of a cell (for tests and hit testing).
    QPoint cellCenter(int column, int row) const;
    int columnCount() const;

    // Opens the inline editor on the current cell, pre-filled with `initial`.
    void startEdit(const QString &initial);
    bool isEditing() const;
    // Exposes drawing `name` over the selected cells (creating it when it does not exist)
    // and moves to the next row. Returns false when nothing could be done.
    bool enterDrawing(const QString &name);
    // Clears the exposure of the selected cells.
    void deleteSelection();

    // Fill handle (bottom-right corner of the cell selection): dragging it down
    // repeats the selected pattern (Document::fillCellPattern). Empty rect when
    // the selection has no handle.
    QRect fillHandleRect() const;
    // End edge of a hold (the bottom border of its last cell): dragging it
    // ripples the later cells (Document::rippleCel, Ctrl: all layers). On a hit,
    // returns the layer and a frame inside the hold.
    bool rippleEdgeAt(const QPoint &pos, Uid *layer, int *frame) const;

protected:
    bool event(QEvent *e) override;
    bool eventFilter(QObject *watched, QEvent *e) override;
    void paintEvent(QPaintEvent *e) override;
    void mousePressEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void mouseReleaseEvent(QMouseEvent *e) override;
    void keyPressEvent(QKeyEvent *e) override;
    void contextMenuEvent(QContextMenuEvent *e) override;
    void resizeEvent(QResizeEvent *e) override;
    void scrollContentsBy(int dx, int dy) override;

private:
    struct Hit {
        int column = -1; // -1: none
        int row = -1; // -1: header, -2: below the last frame
        bool eye = false;
        bool frameColumn = false;
    };
    Hit hitTest(const QPoint &pos) const;
    QVector<Layer *> columns() const;
    void updateScrollBars();
    void ensureFrameVisible(int frame);
    void selectRange(int colA, int rowA, int colB, int rowB);
    void commitEditor();
    void cancelEditor();
    void positionEditor();
    bool editableCell(Layer *layer) const;

    Document *m_doc;
    CelThumbs *m_thumbs = nullptr;
    QLineEdit *m_editor = nullptr;
    int m_anchorCol = -1;
    int m_anchorRow = -1;
    bool m_dragging = false;
    enum class Drag { None, FillHandle, RippleEdge };
    Drag m_drag = Drag::None;
    int m_fillTo = 0;
    Uid m_rippleLayer = 0;
    int m_rippleFrame = 0;
    int m_rippleEnd = 0;
    int m_editColumn = -1;
    int m_editRow = -1;
};

} // namespace wp
