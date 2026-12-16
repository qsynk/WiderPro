#pragma once

#include "core/Types.h"
#include "panels/PanelRegistry.h"
#include "panels/timesheet/TimesheetOps.h"

#include <QAbstractScrollArea>
#include <QHash>
#include <QVector>
#include <QWidget>

class QButtonGroup;
class QLineEdit;

namespace wp {

class Document;
class Layer;
struct SheetColors;

// The custom-painted sheet: rows = frames in sheets of Timesheet::framesPerSheet, columns
// Dialogue | one per drawing layer (A, B, C...) | Camera | Memo.
class TimesheetView : public QAbstractScrollArea {
    Q_OBJECT

public:
    enum class Kind { Dialogue, Cel, Camera, Memo };
    struct Column {
        Kind kind = Kind::Cel;
        Uid layer = 0; // Cel columns
        int x = 0; // Content x (right of the frame-number column)
        int w = 0;
        int celIndex = -1; // Position among the cel columns (A = 0)
    };

    static constexpr int kFrameColumnWidth = 66;
    static constexpr int kMinColumnWidth = 36;

    explicit TimesheetView(Document *doc, QWidget *parent = nullptr);

    QVector<Column> columns() const;
    int columnIndex(Kind kind, Uid layer = 0) const; // -1 when absent
    SheetGeometry geometry() const;
    // Viewport position of the middle of a cell (tests, hit testing).
    QPoint cellCenter(int column, int frame) const;
    static QString columnLetter(int celIndex); // A..Z, AA...

    int step() const { return m_step; }
    void setStep(int step);

    // Selection (a frame range in one column). Cel selections are mirrored to the document.
    void select(Kind kind, Uid layer, int anchorFrame, int cursorFrame);
    Kind activeKind() const { return m_kind; }
    Uid activeLayer() const { return m_layer; }
    int selectionFrom() const { return m_from; }
    int selectionTo() const { return m_to; }

    // Editing; all return false when nothing could be done.
    void startEdit(const QString &initial);
    bool isEditing() const { return m_editor != nullptr; }
    bool commitText(const QString &text); // As if typed + Enter in the active column
    void deleteSelection();
    bool applyMouthShape(const QString &shape); // Empty clears
    bool applyDialogue(const QString &speaker, const QString &text);
    bool applyChart(int count, ChartSpacing spacing, const QVector<double> &custom = {});
    void editDialogue(); // Asks speaker + text
    void addChartDialog(); // Asks count + spacing

    int columnWidth(Kind kind, Uid layer) const;
    void setColumnWidth(Kind kind, Uid layer, int width);

signals:
    void selectionChanged();

protected:
    bool event(QEvent *e) override;
    bool eventFilter(QObject *watched, QEvent *e) override;
    void paintEvent(QPaintEvent *e) override;
    void mousePressEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void mouseReleaseEvent(QMouseEvent *e) override;
    void mouseDoubleClickEvent(QMouseEvent *e) override;
    void keyPressEvent(QKeyEvent *e) override;
    void contextMenuEvent(QContextMenuEvent *e) override;
    void resizeEvent(QResizeEvent *e) override;
    void scrollContentsBy(int dx, int dy) override;

private:
    struct Hit {
        int column = -1;
        int frame = -3; // >= 0 row; -1 sheet header; -2 below last; -3 column header
        bool frameColumn = false;
        int resizeColumn = -1; // Cursor on the right edge of this column's header
    };
    Hit hitTest(const QPoint &pos) const;
    Layer *activeLayer_() const;
    bool editable() const; // Active column accepts edits
    int lastFrame() const;
    void updateScrollBars();
    void ensureFrameVisible(int frame);
    void syncFromDocument();
    void commitEditor(bool restoreFocus = true);
    const Layer *cachedLayer(Uid uid) const;
    void cancelEditor();
    void positionEditor();
    void moveCursor(int dFrame, int dColumn, bool extend);
    int yOfFrame(int frame) const; // Viewport y of the row top
    QString widthId(Kind kind, Uid layer) const;
    SheetColors sheetColors() const;

    Document *m_doc;
    QLineEdit *m_editor = nullptr;
    Kind m_kind = Kind::Cel;
    Uid m_layer = 0;
    int m_anchor = 0;
    int m_from = 0;
    int m_to = 0;
    int m_step = 1;
    bool m_dragging = false;
    bool m_internal = false; // Selection change originates here
    int m_resizeColumn = -1;
    int m_resizeStartX = 0;
    int m_resizeStartW = 0;
    QHash<QString, int> m_widths;
    mutable QVector<Column> m_columns;
    mutable QHash<Uid, Layer *> m_layerIndex;
    mutable bool m_columnsValid = false;
    QString m_lastSpeaker;
    QString m_editorInitial;
};

// The Timesheet panel: toolbar + sheet.
class TimesheetPanel : public QWidget {
    Q_OBJECT

public:
    TimesheetPanel(const AppContext &ctx, QWidget *parent = nullptr);
    TimesheetView *view() const { return m_view; }

private:
    void refreshIcons();

    AppContext m_ctx;
    TimesheetView *m_view = nullptr;
    QButtonGroup *m_steps = nullptr;
    QWidget *m_toolbar = nullptr;
};

} // namespace wp
