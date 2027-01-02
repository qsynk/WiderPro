#pragma once

#include "core/Document.h"
#include "core/Scene.h"
#include "panels/PanelRegistry.h"
#include "widgets/kit/Kit.h"

#include <QHash>
#include <QPoint>
#include <QPointer>
#include <QRect>
#include <QVector>
#include <QWidget>

class QLineEdit;
class QScrollBar;
class QSlider;
class QSplitter;
class QSpinBox;
class QDoubleSpinBox;
class QToolButton;

class QMenu;

namespace wp {

class CelThumbs;
class SoundRows;
class PlaybackController;

namespace kit {
    class IconButton;
}

// Ruler flags without a timeline on screen (commands).
namespace flags {
    bool add(Document &doc, int frame);
    void remove(Document &doc, int frame);
    // The frame of the flag after (1) or before (-1) `frame`, or -1.
    int next(const Scene &scene, int frame, int direction);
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
    // Frames the canvas holds ready to play, marked under the ruler.
    void setReadyFrames(const QList<int> &frames);
    const QList<int> &readyFrames() const { return m_ready; }
    int rowHeight() const { return m_rowHeight; }
    // Rows from 32 up show the drawings in the cells.
    void setRowHeight(int height);
    // A second view beside the first, on the same project: no layer names, its
    // own zoom and place, and it stays there while the playhead moves.
    void setSecond();
    bool isSecond() const { return m_second; }
    int firstShownFrame() const;
    void showFrom(int frame); // Puts `frame` at the left edge
    QScrollBar *verticalBar() const { return m_vbar; }
    bool cellAt(const QPoint &pos, int *row, int *frame) const;
    void ensureFrameVisible(int frame);
    void ensureLayerVisible(Uid layer); // Scrolls its row into the view

    // --- Operations (all undoable through Document) -----------------------------
    bool canDrop(Uid layer, Uid target, DropPos pos) const;
    bool moveLayerTo(Uid layer, Uid target, DropPos pos);
    bool moveSelectedCells(int delta);
    // Moves (or copies) the selected cels by frames and by layers.
    bool moveSelection(int delta, int rows, bool copy);
    // Cel clipboard and editing on the selection (or the cel at the playhead).
    void copyCels();
    void cutCels();
    void pasteCels();
    void duplicateCels();
    // The card that changes how long the selected cels are held, with preview.
    void openTiming();
    // The card for the note of the cel at the playhead.
    void openNote();
    // The card that plans the in-betweens after the cel at the playhead.
    void openPlan();
    // Frames of the cel [from, to] where its in-betweens are planned.
    static QVector<int> plannedFrames(const Layer *layer, int from, int to);
    kit::Card *card() const { return m_card; }
    // --- Ruler ------------------------------------------------------------------
    // --- Options ----------------------------------------------------------------
    bool pictures() const { return m_pictures; }
    void setPictures(bool on);
    bool secondsRuler() const { return m_seconds; }
    void setSecondsRuler(bool on);
    bool followsPlayhead() const { return m_follow; }
    void setFollowPlayhead(bool on);
    bool scrubsByDrawing() const { return m_scrubDrawings; }
    void setScrubByDrawing(bool on);
    void pushDrawingOptions();
    void addFlag(int frame, bool rename = false);
    void beginRenameFlag(int frame);
    void openFlagList();
    QRect flagRect(int index) const;
    // Where the handle of the first (or last) frame that plays is.
    int rangeHandleX(bool start) const;
    // The handles that choose the frames edited together.
    int multiHandleX(bool start) const;
    // Move, scale and turn all drawings of that range, with preview.
    void openMultiTransform();
    // The two handles of a cel: its number (start) and its length (end).
    enum class Handle { None, Start, End };
    Handle handleAt(const QPoint &pos, Uid *layer, int *frame) const;
    // Where the number and the length are written; empty when they do not fit.
    QRect celNumberRect(int row, int frame) const;
    QRect celLengthRect(int row, int frame) const;
    bool moveKeyframe(Uid layer, int from, int to);
    void clearSelectedCells();
    void expandAll(bool expand);
    void beginRenameLayer(Uid uid);
    void beginRenameDrawing(int row, int frame);
    bool isEditing() const;
    void commitEdit();

signals:
    void frameWidthChanged(int width);
    void rowHeightChanged(int height);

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

    enum class Drag {
        None,
        Scrub,
        Select,
        MoveCells,
        MoveKey,
        Layer,
        ResizeTree,
        RippleEdge,
        StartEdge,
        FillHandle,
        Flag,
        RangeStart,
        RangeEnd,
        MultiStart,
        MultiEnd
    };
    enum class EditMode { None, LayerName, DrawingName, FlagName };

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
    struct CelParts {
        QRect block, number, length;
    };
    CelParts celParts(int row, const Layer *l, int from, int to) const;
    void clickCell(int row, int frame);
    void loadOptions();
    void scrubSound(int frame);
    int scrubFrame(int x) const;
    int flagAt(const QPoint &pos) const;
    std::pair<int, int> playSpan() const;
    void paintMarks(QPainter &p) const;
    void paintInstructions(QPainter &p) const;
    void addInstructionMenu(QMenu &menu, int frame);
    bool rulerPress(const QPoint &pos);
    void rulerDrag(const QPoint &pos);
    void setRangeEdge(bool start, int frame);
    void showRulerMenu(const QPoint &globalPos, const QPoint &pos);
    void showCard(QWidget *content, const QRect &anchorInWindow);
    kit::Card *newCard(QWidget *content, int frame, int row);
    int m_plans = 0;
    int m_dragFlag = 0; // Frame of the flag being dragged
    int m_flagDrags = 0; // One undo step per drag
    int m_flagGrab = 0; // Where on the flag it was taken
    int m_editFlag = 0;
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

    SoundRows *m_soundRows = nullptr;
    QList<int> m_ready;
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
    bool m_second = false;
    int m_rowHeight = 36;
    CelThumbs *m_thumbs;
    bool m_pictures = true, m_seconds = false, m_follow = true, m_scrubDrawings = false;
    QPointer<kit::Card> m_card;
    int m_hoverRow = -1;

    Drag m_drag = Drag::None;
    QPoint m_pressPos;
    int m_anchorRow = -1;
    int m_anchorFrame = -1;
    int m_pressFrame = 0;
    int m_dragDelta = 0;
    int m_dragRows = 0;
    bool m_copyDrag = false;
    int m_newStart = 0; // First frame of the cel while its number is dragged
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
    void openOptions();
    kit::Card *card() const { return m_card; }
    bool isCollapsed() const { return m_collapsed; }
    void setCollapsed(bool on);
    void setAutoHeight(bool on, int maxRows);
    // The second view of the same project, for long scenes; null when not split.
    TimelineView *secondView() const { return m_second; }
    bool isSplit() const { return m_second != nullptr; }
    void setSplit(bool on);
    // Height of the panel that shows the layers there are, up to the limit.
    int fittingHeight() const;

private:
    QWidget *makeBar();
    kit::IconButton *button(const char *command, const QString &iconName, const QString &tip);
    void refreshPlaying();
    void refresh();
    void refreshCels();
    QWidget *m_multiButtons = nullptr;
    kit::IconButton *m_multi = nullptr;
    void applyHeight();
    // The row of the splitter that holds the panel, and that splitter.
    QSplitter *splitAbove(QWidget **child);
    // Another tab took the place of the folded panel: it needs its room back.
    void giveRoomBack();
    int m_around = 0; // Header and margins of what holds the panel
    void hideEvent(QHideEvent *event) override;
    void showEvent(QShowEvent *event) override;

    QWidget *m_bar = nullptr;
    kit::IconButton *m_collapse = nullptr, *m_options = nullptr;
    bool m_collapsed = false, m_autoHeight = false, m_restoreHeight = false;
    int m_maxRows = 6, m_openHeight = 0;

    QWidget *m_drawingButtons = nullptr, *m_celButtons = nullptr;
    kit::IconButton *m_paste = nullptr;
    QPointer<Document> m_doc;
    QPointer<PlaybackController> m_playback;
    TimelineView *m_view;
    TimelineView *m_second = nullptr;
    QSplitter *m_views = nullptr;
    CanvasView *m_canvas = nullptr;
    kit::IconButton *m_split = nullptr;
    kit::IconButton *m_play = nullptr, *m_loop = nullptr, *m_autoKey = nullptr;
    QToolButton *m_time = nullptr;
    QSlider *m_zoom = nullptr;
    QPointer<kit::Card> m_card;
};

} // namespace wp
