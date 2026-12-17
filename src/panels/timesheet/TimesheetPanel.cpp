// Timesheet: the Japanese paper-style exposure sheet (タイムシート).

#include "panels/timesheet/TimesheetPanel.h"

#include "app/ActionManager.h"
#include "app/Theme.h"
#include "core/Document.h"
#include "widgets/KeyUtil.h"
#include "panels/timesheet/TimesheetPaint.h"

#include <QAction>
#include <QButtonGroup>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMouseEvent>
#include <QPaintEvent>
#include <QPainter>
#include <QScrollBar>
#include <QSpinBox>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <set>

namespace wp {

namespace {

constexpr int kEdgeGrab = 4;

QString celLetter(int i)
{
    QString s;
    int n = i;
    do {
        s.prepend(QChar(QLatin1Char('A').unicode() + n % 26));
        n = n / 26 - 1;
    } while (n >= 0);
    return s;
}

} // namespace

QString TimesheetView::columnLetter(int celIndex)
{
    return celLetter(std::max(0, celIndex));
}

TimesheetView::TimesheetView(Document *doc, QWidget *parent)
    : QAbstractScrollArea(parent)
    , m_doc(doc)
{
    setFrameShape(QFrame::NoFrame);
    setFocusPolicy(Qt::StrongFocus);
    setMouseTracking(true);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    QFont f = font();
    f.setPixelSize(11);
    viewport()->setFont(f);

    auto refresh = [this]() {
        updateScrollBars();
        positionEditor();
        viewport()->update();
    };
    connect(m_doc, &Document::exposureChanged, this, refresh);
    connect(m_doc, &Document::timesheetChanged, this, refresh);
    connect(m_doc, &Document::layerChanged, this, [this, refresh]() {
        m_columnsValid = false;
        refresh();
    });
    connect(m_doc, &Document::drawingChanged, this, refresh);
    connect(m_doc, &Document::sceneSettingsChanged, this, refresh);
    connect(m_doc, &Document::layersChanged, this, [this, refresh]() {
        m_columnsValid = false;
        cancelEditor();
        if (m_kind == Kind::Cel && !m_doc->scene().findLayer(m_layer))
            syncFromDocument();
        refresh();
    });
    connect(m_doc, &Document::documentReset, this, [this, refresh]() {
        m_columnsValid = false;
        cancelEditor();
        m_widths.clear();
        m_from = m_to = m_anchor = 0;
        syncFromDocument();
        refresh();
    });
    connect(m_doc, &Document::currentLayerChanged, this, [this]() {
        if (!m_internal)
            syncFromDocument();
        viewport()->update();
    });
    connect(m_doc, &Document::cellSelectionChanged, this, [this]() {
        if (!m_internal)
            syncFromDocument();
        viewport()->update();
    });
    connect(m_doc, &Document::currentFrameChanged, this, [this](int fr) {
        if (!m_internal) {
            m_from = m_to = m_anchor = std::clamp(fr, 0, lastFrame());
            emit selectionChanged();
        }
        ensureFrameVisible(fr);
        viewport()->update();
    });
    connect(ThemeNotifier::instance(), &ThemeNotifier::themeChanged, this,
        [this]() { viewport()->update(); });
    syncFromDocument();
    updateScrollBars();
}

int TimesheetView::lastFrame() const
{
    return std::max(0, m_doc->scene().frameCount - 1);
}

SheetGeometry TimesheetView::geometry() const
{
    SheetGeometry g;
    g.framesPerSheet = std::max(1, m_doc->scene().timesheet.framesPerSheet);
    g.fps = std::max(1, int(std::lround(m_doc->scene().fps)));
    g.rowHeight = 20;
    g.sheetHeaderHeight = 24;
    g.columnHeaderHeight = 46;
    return g;
}

QString TimesheetView::widthId(Kind kind, Uid layer) const
{
    switch (kind) {
    case Kind::Dialogue:
        return QStringLiteral("dialogue");
    case Kind::Camera:
        return QStringLiteral("camera");
    case Kind::Memo:
        return QStringLiteral("memo");
    default:
        return QString::number(layer);
    }
}

int TimesheetView::columnWidth(Kind kind, Uid layer) const
{
    const auto it = m_widths.constFind(widthId(kind, layer));
    if (it != m_widths.constEnd())
        return it.value();
    switch (kind) {
    case Kind::Dialogue:
        return 64;
    case Kind::Camera:
        return 78;
    case Kind::Memo:
        return 100;
    default:
        return 104;
    }
}

void TimesheetView::setColumnWidth(Kind kind, Uid layer, int width)
{
    m_widths.insert(widthId(kind, layer), std::max(kMinColumnWidth, width));
    m_columnsValid = false;
    updateScrollBars();
    positionEditor();
    viewport()->update();
}

const Layer *TimesheetView::cachedLayer(Uid uid) const
{
    columns(); // Makes sure the layer index is current
    return m_layerIndex.value(uid, nullptr);
}

QVector<TimesheetView::Column> TimesheetView::columns() const
{
    if (m_columnsValid)
        return m_columns;
    QVector<Column> out;
    m_layerIndex.clear();
    int x = 0;
    auto add = [&](Kind k, Uid layer, int celIndex) {
        Column c;
        c.kind = k;
        c.layer = layer;
        c.x = x;
        c.w = columnWidth(k, layer);
        c.celIndex = celIndex;
        out.push_back(c);
        x += c.w;
    };
    add(Kind::Dialogue, 0, -1);
    int i = 0;
    for (Layer *l : m_doc->scene().drawingLayers()) {
        m_layerIndex.insert(l->uid, l);
        add(Kind::Cel, l->uid, i++);
    }
    add(Kind::Camera, 0, -1);
    add(Kind::Memo, 0, -1);
    m_columns = out;
    m_columnsValid = true;
    return out;
}

int TimesheetView::columnIndex(Kind kind, Uid layer) const
{
    const QVector<Column> &cols = m_columnsValid ? m_columns : (columns(), m_columns);
    for (int i = 0; i < cols.size(); ++i)
        if (cols[i].kind == kind && (kind != Kind::Cel || cols[i].layer == layer))
            return i;
    return -1;
}

int TimesheetView::yOfFrame(int frame) const
{
    return geometry().columnHeaderHeight + geometry().rowTop(frame) - verticalScrollBar()->value();
}

QPoint TimesheetView::cellCenter(int column, int frame) const
{
    const QVector<Column> cols = columns();
    column = std::clamp(column, 0, int(cols.size()) - 1);
    const Column &c = cols[column];
    return QPoint(kFrameColumnWidth + c.x + c.w / 2 - horizontalScrollBar()->value(),
        yOfFrame(frame) + geometry().rowHeight / 2);
}

void TimesheetView::setStep(int step)
{
    m_step = std::clamp(step, 1, 4);
}

void TimesheetView::updateScrollBars()
{
    const QVector<Column> cols = columns();
    const int contentW = kFrameColumnWidth + (cols.isEmpty() ? 0 : cols.last().x + cols.last().w);
    const SheetGeometry g = geometry();
    const int viewH = std::max(0, viewport()->height() - g.columnHeaderHeight);
    horizontalScrollBar()->setRange(0, std::max(0, contentW - viewport()->width()));
    horizontalScrollBar()->setPageStep(viewport()->width());
    horizontalScrollBar()->setSingleStep(24);
    verticalScrollBar()->setRange(0, std::max(0, g.contentHeight(m_doc->scene().frameCount) - viewH));
    verticalScrollBar()->setPageStep(viewH);
    verticalScrollBar()->setSingleStep(g.rowHeight);
}

void TimesheetView::resizeEvent(QResizeEvent *e)
{
    QAbstractScrollArea::resizeEvent(e);
    updateScrollBars();
    positionEditor();
}

void TimesheetView::scrollContentsBy(int, int)
{
    viewport()->update();
    positionEditor();
}

void TimesheetView::ensureFrameVisible(int frame)
{
    const SheetGeometry g = geometry();
    frame = std::clamp(frame, 0, lastFrame());
    const int top = g.rowTop(frame);
    const int viewH = std::max(0, viewport()->height() - g.columnHeaderHeight);
    QScrollBar *sb = verticalScrollBar();
    if (top - g.sheetHeaderHeight * (g.rowInSheet(frame) == 0 ? 1 : 0) < sb->value())
        sb->setValue(top - (g.rowInSheet(frame) == 0 ? g.sheetHeaderHeight : 0));
    else if (top + g.rowHeight > sb->value() + viewH)
        sb->setValue(top + g.rowHeight - viewH);
}

SheetColors TimesheetView::sheetColors() const
{
    const ThemeColors &c = Theme::colors();
    SheetColors s;
    s.paper = c.panel;
    s.paperAlt = c.panelAlt;
    s.text = c.text;
    s.dim = c.textDim;
    s.grid = c.border;
    s.grid.setAlpha(90);
    s.rule = c.textDim;
    s.rule.setAlpha(150);
    s.heavy = c.text;
    s.heavy.setAlpha(190);
    s.hold = c.exposure;
    s.key = c.keyframe;
    s.breakdown = c.breakdown;
    s.inbetween = c.inbetween;
    s.accent = c.accent;
    s.dialogueFill = c.panelAlt;
    return s;
}

// --- Selection ----------------------------------------------------------------

Layer *TimesheetView::activeLayer_() const
{
    return m_kind == Kind::Cel ? const_cast<Layer *>(cachedLayer(m_layer)) : nullptr;
}

bool TimesheetView::editable() const
{
    if (m_kind != Kind::Cel)
        return true;
    Layer *l = activeLayer_();
    return l && l->isDrawingLayer() && !l->isEffectivelyLocked();
}

void TimesheetView::select(Kind kind, Uid layer, int anchorFrame, int cursorFrame)
{
    const int last = lastFrame();
    anchorFrame = std::clamp(anchorFrame, 0, last);
    cursorFrame = std::clamp(cursorFrame, 0, last);
    m_internal = true;
    m_kind = kind;
    m_layer = kind == Kind::Cel ? layer : 0;
    m_anchor = anchorFrame;
    m_from = std::min(anchorFrame, cursorFrame);
    m_to = std::max(anchorFrame, cursorFrame);
    if (kind == Kind::Cel && m_doc->scene().findLayer(layer)) {
        m_doc->setCurrentLayer(layer);
        CellSelection sel;
        sel.layers.push_back(layer);
        sel.from = m_from;
        sel.to = m_to;
        m_doc->setCellSelection(sel);
    }
    m_doc->setCurrentFrame(cursorFrame);
    m_internal = false;
    ensureFrameVisible(cursorFrame);
    viewport()->update();
    emit selectionChanged();
}

void TimesheetView::syncFromDocument()
{
    // Follow selection changes made elsewhere (timeline, xsheet, canvas).
    const CellSelection &sel = m_doc->cellSelection();
    const int last = lastFrame();
    if (!sel.isEmpty()) {
        m_kind = Kind::Cel;
        const Uid cur = m_doc->currentLayerUid();
        m_layer = sel.layers.contains(cur) ? cur : sel.layers.first();
        m_from = std::clamp(sel.from, 0, last);
        m_to = std::clamp(sel.to, m_from, last);
        m_anchor = m_from;
    } else {
        if (m_kind == Kind::Cel) {
            Layer *cur = m_doc->currentLayer();
            m_layer = cur && cur->isDrawingLayer() ? cur->uid : 0;
            if (!m_layer) {
                const QVector<Layer *> cels = m_doc->scene().drawingLayers();
                m_layer = cels.isEmpty() ? 0 : cels.first()->uid;
            }
        }
        m_from = m_to = m_anchor = std::clamp(m_doc->currentFrame(), 0, last);
    }
    emit selectionChanged();
}

void TimesheetView::moveCursor(int dFrame, int dColumn, bool extend)
{
    const QVector<Column> cols = columns();
    int ci = columnIndex(m_kind, m_layer);
    if (ci < 0)
        ci = 1 < cols.size() ? 1 : 0;
    ci = std::clamp(ci + dColumn, 0, int(cols.size()) - 1);
    const int cursor = (m_anchor == m_from ? m_to : m_from);
    const int nf = std::clamp(cursor + dFrame, 0, lastFrame());
    const Column &c = cols[ci];
    const bool sameColumn = c.kind == m_kind && c.layer == m_layer;
    select(c.kind, c.layer, extend && sameColumn ? m_anchor : nf, nf);
}

// --- Mouse ----------------------------------------------------------------------

TimesheetView::Hit TimesheetView::hitTest(const QPoint &pos) const
{
    Hit h;
    const SheetGeometry g = geometry();
    const QVector<Column> cols = columns();
    const int sx = horizontalScrollBar()->value();
    const int sy = verticalScrollBar()->value();
    if (pos.x() < kFrameColumnWidth) {
        h.frameColumn = true;
    } else {
        const int x = pos.x() - kFrameColumnWidth + sx;
        for (int i = 0; i < cols.size(); ++i)
            if (x >= cols[i].x && x < cols[i].x + cols[i].w) {
                h.column = i;
                break;
            }
    }
    if (pos.y() < g.columnHeaderHeight) {
        h.frame = -3;
        const int x = pos.x() - kFrameColumnWidth + sx;
        for (int i = 0; i < cols.size(); ++i)
            if (std::abs(x - (cols[i].x + cols[i].w)) <= kEdgeGrab && pos.x() >= kFrameColumnWidth)
                h.resizeColumn = i;
    } else {
        h.frame = g.frameAtY(pos.y() - g.columnHeaderHeight + sy, m_doc->scene().frameCount);
    }
    return h;
}

void TimesheetView::mousePressEvent(QMouseEvent *e)
{
    setFocus();
    commitEditor();
    if (e->button() != Qt::LeftButton && e->button() != Qt::RightButton) {
        QAbstractScrollArea::mousePressEvent(e);
        return;
    }
    const Hit h = hitTest(e->position().toPoint());
    const QVector<Column> cols = columns();
    if (e->button() == Qt::LeftButton && h.frame == -3 && h.resizeColumn >= 0) {
        m_resizeColumn = h.resizeColumn;
        m_resizeStartX = e->position().toPoint().x();
        m_resizeStartW = cols[h.resizeColumn].w;
        return;
    }
    if (h.frame == -3) { // Column header: make the cel layer current
        if (h.column >= 0 && cols[h.column].kind == Kind::Cel)
            m_doc->setCurrentLayer(cols[h.column].layer);
        return;
    }
    if (h.frameColumn) {
        if (h.frame >= 0)
            select(m_kind, m_layer, h.frame, h.frame);
        return;
    }
    if (h.column < 0 || h.frame < 0)
        return;
    const Column &c = cols[h.column];
    if (e->button() == Qt::RightButton) {
        const bool inside = c.kind == m_kind && c.layer == m_layer && h.frame >= m_from
            && h.frame <= m_to;
        if (!inside)
            select(c.kind, c.layer, h.frame, h.frame);
        return;
    }
    const bool extend = (e->modifiers() & Qt::ShiftModifier) && c.kind == m_kind
        && c.layer == m_layer;
    select(c.kind, c.layer, extend ? m_anchor : h.frame, h.frame);
    m_dragging = true;
}

void TimesheetView::mouseMoveEvent(QMouseEvent *e)
{
    const QPoint p = e->position().toPoint();
    if (m_resizeColumn >= 0) {
        const QVector<Column> cols = columns();
        if (m_resizeColumn < cols.size()) {
            const Column &c = cols[m_resizeColumn];
            setColumnWidth(c.kind, c.layer, m_resizeStartW + p.x() - m_resizeStartX);
        }
        return;
    }
    if (!m_dragging) {
        const Hit h = hitTest(p);
        setCursor(h.frame == -3 && h.resizeColumn >= 0 ? Qt::SplitHCursor : Qt::ArrowCursor);
        return;
    }
    const SheetGeometry g = geometry();
    int fr = g.frameAtY(p.y() - g.columnHeaderHeight + verticalScrollBar()->value(),
        m_doc->scene().frameCount);
    if (fr == -2)
        fr = lastFrame();
    if (fr >= 0)
        select(m_kind, m_layer, m_anchor, fr);
    if (p.y() > viewport()->height() - 4)
        verticalScrollBar()->setValue(verticalScrollBar()->value() + g.rowHeight);
    else if (p.y() < g.columnHeaderHeight + 4)
        verticalScrollBar()->setValue(verticalScrollBar()->value() - g.rowHeight);
}

void TimesheetView::mouseReleaseEvent(QMouseEvent *e)
{
    m_dragging = false;
    m_resizeColumn = -1;
    e->accept();
}

void TimesheetView::mouseDoubleClickEvent(QMouseEvent *e)
{
    const Hit h = hitTest(e->position().toPoint());
    if (h.column < 0 || h.frame < 0)
        return;
    if (m_kind == Kind::Dialogue) {
        editDialogue();
    } else if (m_kind == Kind::Cel) {
        Layer *l = activeLayer_();
        startEdit(l ? l->drawingNameAt(m_from) : QString());
    } else {
        const Timesheet &ts = m_doc->scene().timesheet;
        const QMap<int, QString> &m = m_kind == Kind::Camera ? ts.cameraNotes : ts.memos;
        startEdit(m.value(m_from));
    }
}

// --- Keyboard ---------------------------------------------------------------------

bool TimesheetView::event(QEvent *e)
{
    if (e->type() == QEvent::ShortcutOverride) {
        auto *ke = static_cast<QKeyEvent *>(e);
        const Qt::KeyboardModifiers mods = ke->modifiers() & ~Qt::KeypadModifier;
        const int k = ke->key();
        const bool plain = (mods & ~Qt::ShiftModifier) == Qt::NoModifier;
        if (!isPlainKey(ke))
            return QAbstractScrollArea::event(e);
        if (k == Qt::Key_Delete || k == Qt::Key_Backspace || k == Qt::Key_Return
            || k == Qt::Key_Enter || k == Qt::Key_Up || k == Qt::Key_Down || k == Qt::Key_Left
            || k == Qt::Key_Right
            || (plain && !ke->text().isEmpty() && ke->text().at(0).isPrint()
                && !ke->text().at(0).isSpace())) {
            e->accept();
            return true;
        }
    }
    return QAbstractScrollArea::event(e);
}

bool TimesheetView::eventFilter(QObject *watched, QEvent *e)
{
    if (watched == m_editor && m_editor) {
        if (e->type() == QEvent::KeyPress) {
            const int k = static_cast<QKeyEvent *>(e)->key();
            if (k == Qt::Key_Escape) {
                cancelEditor();
                return true;
            }
            if (k == Qt::Key_Return || k == Qt::Key_Enter) {
                commitEditor();
                return true;
            }
        }
        if (e->type() == QEvent::ShortcutOverride) {
            const int k = static_cast<QKeyEvent *>(e)->key();
            if (k == Qt::Key_Escape || k == Qt::Key_Delete || k == Qt::Key_Backspace) {
                e->accept();
                return true;
            }
        }
        if (e->type() == QEvent::FocusOut) {
            commitEditor(false);
            return false;
        }
    }
    return QAbstractScrollArea::eventFilter(watched, e);
}

void TimesheetView::keyPressEvent(QKeyEvent *e)
{
    const int k = e->key();
    const Qt::KeyboardModifiers mods = e->modifiers() & ~Qt::KeypadModifier;
    const bool shift = mods & Qt::ShiftModifier;
    if (k == Qt::Key_Delete || k == Qt::Key_Backspace) {
        deleteSelection();
        return;
    }
    if (k == Qt::Key_Up || k == Qt::Key_Down) {
        moveCursor(k == Qt::Key_Up ? -1 : 1, 0, shift);
        return;
    }
    if (k == Qt::Key_Left || k == Qt::Key_Right) {
        moveCursor(0, k == Qt::Key_Left ? -1 : 1, false);
        return;
    }
    if (k == Qt::Key_Return || k == Qt::Key_Enter) {
        if (m_kind == Kind::Dialogue) {
            editDialogue();
        } else if (m_kind == Kind::Cel) {
            Layer *l = activeLayer_();
            startEdit(l ? l->drawingNameAt(m_from) : QString());
        } else {
            const Timesheet &ts = m_doc->scene().timesheet;
            startEdit((m_kind == Kind::Camera ? ts.cameraNotes : ts.memos).value(m_from));
        }
        return;
    }
    if ((mods & ~Qt::ShiftModifier) == Qt::NoModifier && !e->text().isEmpty()
        && e->text().at(0).isPrint() && !e->text().at(0).isSpace()) {
        if (m_kind == Kind::Dialogue) {
            editDialogue();
        } else {
            startEdit(e->text());
        }
        return;
    }
    QAbstractScrollArea::keyPressEvent(e);
}

// --- Editing ----------------------------------------------------------------------

void TimesheetView::startEdit(const QString &initial)
{
    if (m_kind == Kind::Dialogue || !editable())
        return;
    const int ci = columnIndex(m_kind, m_layer);
    if (ci < 0)
        return;
    cancelEditor();
    ensureFrameVisible(m_from);
    m_editor = new QLineEdit(viewport());
    m_editor->setFrame(false);
    m_editor->setMaxLength(m_kind == Kind::Cel ? 32 : 120);
    m_editor->setText(initial);
    m_editorInitial = initial.trimmed();
    m_editor->setStyleSheet(QStringLiteral("QLineEdit { padding: 0 4px; }"));
    m_editor->installEventFilter(this);
    positionEditor();
    m_editor->show();
    m_editor->setFocus();
    m_editor->end(false);
}

void TimesheetView::positionEditor()
{
    if (!m_editor)
        return;
    const int ci = columnIndex(m_kind, m_layer);
    if (ci < 0) {
        cancelEditor();
        return;
    }
    const QVector<Column> cols = columns();
    const Column &c = cols[ci];
    const int x = kFrameColumnWidth + c.x - horizontalScrollBar()->value();
    m_editor->setGeometry(x + 1, yOfFrame(m_from), c.w - 1, geometry().rowHeight);
}

void TimesheetView::commitEditor(bool restoreFocus)
{
    if (!m_editor)
        return;
    QLineEdit *ed = m_editor;
    m_editor = nullptr; // Prevents re-entry through the focus-out filter
    const QString text = ed->text().trimmed();
    ed->hide();
    ed->deleteLater();
    if (restoreFocus)
        setFocus();
    if (!text.isEmpty())
        commitText(text);
    else if ((m_kind == Kind::Camera || m_kind == Kind::Memo) && !m_editorInitial.isEmpty())
        deleteSelection(); // Clearing a note's text clears the note
}

void TimesheetView::cancelEditor()
{
    if (!m_editor)
        return;
    QLineEdit *ed = m_editor;
    m_editor = nullptr;
    ed->hide();
    ed->deleteLater();
    setFocus();
}

bool TimesheetView::commitText(const QString &raw)
{
    const QString text = raw.trimmed();
    if (text.isEmpty() || !editable())
        return false;
    const int last = lastFrame();
    switch (m_kind) {
    case Kind::Cel: {
        const Uid layer = m_layer;
        int next = -1;
        if (m_from == m_to) {
            next = timesheet::enterDrawing(m_doc, layer, m_from, text, m_step);
        } else if (timesheet::exposeNamed(m_doc, layer, m_from, m_to, text)) {
            next = std::min(m_to + 1, last);
        }
        if (next < 0)
            return false;
        select(Kind::Cel, layer, next, next);
        return true;
    }
    case Kind::Camera:
    case Kind::Memo: {
        const int to = m_to;
        timesheet::setNote(m_doc,
            m_kind == Kind::Camera ? timesheet::NoteColumn::Camera : timesheet::NoteColumn::Memo,
            m_from, to, text);
        const int next = std::min(to + 1, last);
        select(m_kind, 0, next, next);
        return true;
    }
    case Kind::Dialogue:
        return applyDialogue(m_lastSpeaker, text);
    }
    return false;
}

void TimesheetView::deleteSelection()
{
    if (!editable())
        return;
    switch (m_kind) {
    case Kind::Cel:
        m_doc->clearCells(m_layer, m_from, m_to);
        break;
    case Kind::Camera:
        timesheet::setNote(m_doc, timesheet::NoteColumn::Camera, m_from, m_to, QString());
        break;
    case Kind::Memo:
        timesheet::setNote(m_doc, timesheet::NoteColumn::Memo, m_from, m_to, QString());
        break;
    case Kind::Dialogue:
        timesheet::clearDialogue(m_doc, m_from, m_to);
        break;
    }
}

bool TimesheetView::applyMouthShape(const QString &shape)
{
    if (m_kind != Kind::Cel || !editable())
        return false;
    timesheet::setCellNotes(m_doc, m_layer, m_from, m_to, shape);
    return true;
}

bool TimesheetView::applyDialogue(const QString &speaker, const QString &text)
{
    if (m_kind != Kind::Dialogue)
        return false;
    if (!speaker.isEmpty())
        m_lastSpeaker = speaker;
    timesheet::setDialogue(m_doc, m_from, m_to, speaker, text);
    return true;
}

bool TimesheetView::applyChart(int count, ChartSpacing spacing, const QVector<double> &custom)
{
    if (m_kind != Kind::Cel || !editable())
        return false;
    return timesheet::addChart(m_doc, m_layer, m_from, count, spacing, custom);
}

void TimesheetView::editDialogue()
{
    if (m_kind != Kind::Dialogue)
        return;
    const Timesheet &ts = m_doc->scene().timesheet;
    // Copy the entry: the vector can change while the modal dialog runs.
    const DialogueEntry *found = ts.dialogueAt(m_from);
    const bool hasExisting = found != nullptr;
    const DialogueEntry existingCopy = found ? *found : DialogueEntry();
    const DialogueEntry *existing = hasExisting ? &existingCopy : nullptr;
    QStringList speakers;
    for (const DialogueEntry &d : ts.dialogue)
        if (!d.speaker.isEmpty() && !speakers.contains(d.speaker))
            speakers << d.speaker;

    QDialog dlg(this);
    dlg.setWindowTitle(tr("Dialogue"));
    auto *form = new QFormLayout(&dlg);
    form->setContentsMargins(16, 16, 16, 16);
    form->setSpacing(8);
    auto *range = new QLabel(tr("Frames %1 – %2 (%3)")
                                 .arg(m_from + 1)
                                 .arg(m_to + 1)
                                 .arg(secondsPlusFrames(m_to - m_from + 1, m_doc->scene().fps)));
    range->setEnabled(false);
    form->addRow(range);
    auto *speaker = new QComboBox;
    speaker->setEditable(true);
    speaker->addItems(speakers);
    speaker->setCurrentText(existing ? existing->speaker : m_lastSpeaker);
    form->addRow(tr("Speaker"), speaker);
    auto *text = new QLineEdit(existing ? existing->text : QString());
    text->setMinimumWidth(260);
    text->setPlaceholderText(tr("One character per frame"));
    form->addRow(tr("Text"), text);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    form->addRow(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    text->setFocus();
    if (dlg.exec() == QDialog::Accepted) {
        // Editing an existing entry from a single-frame selection replaces that whole entry
        // instead of carving a one-frame piece out of it.
        if (existing && m_from == m_to) {
            const int s = existing->start;
            const int e = existing->end;
            m_from = s;
            m_to = e;
        }
        applyDialogue(speaker->currentText().trimmed(), text->text());
    }
}

void TimesheetView::addChartDialog()
{
    Layer *l = activeLayer_();
    if (!l || l->drawingNameAt(m_from).isEmpty())
        return;
    QDialog dlg(this);
    dlg.setWindowTitle(tr("In-between Chart"));
    auto *form = new QFormLayout(&dlg);
    form->setContentsMargins(16, 16, 16, 16);
    form->setSpacing(8);
    auto *title = new QLabel(tr("Key drawing %1").arg(l->drawingNameAt(m_from)));
    title->setEnabled(false);
    form->addRow(title);
    auto *count = new QSpinBox;
    count->setRange(1, 16);
    count->setValue(3);
    form->addRow(tr("In-betweens"), count);
    auto *spacing = new QComboBox;
    spacing->addItem(tr("Even"));
    spacing->addItem(tr("Ease in (slow out of the key)"));
    spacing->addItem(tr("Ease out (slow into the next key)"));
    spacing->addItem(tr("Custom ticks"));
    form->addRow(tr("Spacing"), spacing);
    auto *custom = new QLineEdit(QStringLiteral("0.25 0.5 0.75"));
    custom->setEnabled(false);
    custom->setToolTip(tr("Positions between 0 (this key) and 1 (next key)"));
    form->addRow(tr("Ticks"), custom);
    auto *preview = new QLabel;
    preview->setEnabled(false);
    form->addRow(preview);
    auto update = [=]() {
        custom->setEnabled(spacing->currentIndex() == 3);
        const QVector<double> t = chartTicks(count->value(), ChartSpacing(spacing->currentIndex()),
            parseTicks(custom->text()));
        QStringList parts;
        for (double v : t)
            parts << QString::number(v, 'f', 2);
        preview->setText(parts.join(QStringLiteral("  ")));
    };
    connect(count, &QSpinBox::valueChanged, &dlg, update);
    connect(spacing, &QComboBox::currentIndexChanged, &dlg, update);
    connect(custom, &QLineEdit::textChanged, &dlg, update);
    update();
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    form->addRow(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    if (dlg.exec() == QDialog::Accepted)
        applyChart(count->value(), ChartSpacing(spacing->currentIndex()),
            parseTicks(custom->text()));
}

void TimesheetView::contextMenuEvent(QContextMenuEvent *e)
{
    const Hit h = hitTest(e->pos());
    if (h.column < 0 || h.frame < 0)
        return;
    QMenu menu(this);
    if (m_kind == Kind::Cel) {
        if (QMenu *mouth = menu.addMenu(tr("Mouth Shape"))) {
            for (const QString &s : mouthShapes())
                mouth->addAction(s, this, [this, s]() { applyMouthShape(s); });
            mouth->addSeparator();
            mouth->addAction(tr("Clear"), this, [this]() { applyMouthShape(QString()); });
        }
        menu.addAction(tr("Add In-between Chart..."), this, [this]() { addChartDialog() ; });
        Layer *l = activeLayer_();
        const QString name = l ? l->drawingNameAt(m_from) : QString();
        if (l && !name.isEmpty()) {
            for (const InbetweenChart &c : l->charts)
                if (c.fromDrawing == name) {
                    const Uid uid = l->uid;
                    menu.addAction(tr("Remove In-between Chart"), this,
                        [this, uid, name]() { timesheet::removeChart(m_doc, uid, name); });
                    break;
                }
        }
        menu.addSeparator();
        for (const char *id : { "timeline.extendExposure", "timeline.increase",
                 "timeline.decrease", "timeline.insertCell", "timeline.removeCells" })
            if (QAction *a = ActionManager::instance()->action(QString::fromLatin1(id)))
                menu.addAction(a);
    } else if (m_kind == Kind::Dialogue) {
        menu.addAction(tr("Edit Dialogue..."), this, [this]() { editDialogue(); });
    } else {
        menu.addAction(tr("Edit..."), this, [this]() {
            const Timesheet &ts = m_doc->scene().timesheet;
            startEdit((m_kind == Kind::Camera ? ts.cameraNotes : ts.memos).value(m_from));
        });
    }
    menu.addSeparator();
    menu.addAction(tr("Clear"), this, [this]() { deleteSelection(); });
    menu.exec(e->globalPos());
}

// --- Painting ---------------------------------------------------------------------

void TimesheetView::paintEvent(QPaintEvent *)
{
    const ThemeColors &tc = Theme::colors();
    const SheetColors colors = sheetColors();
    const Scene &scene = m_doc->scene();
    const SheetGeometry g = geometry();
    const QVector<Column> cols = columns();
    const int sx = horizontalScrollBar()->value();
    const int sy = verticalScrollBar()->value();
    const int w = viewport()->width();
    const int h = viewport()->height();
    const int hh = g.columnHeaderHeight;
    const int frames = scene.frameCount;
    const int curFrame = m_doc->currentFrame();
    const int tableRight = kFrameColumnWidth + (cols.isEmpty() ? 0 : cols.last().x + cols.last().w)
        - sx;

    QPainter p(viewport());
    p.fillRect(viewport()->rect(), tc.panel);
    const QFont base = viewport()->font();
    QFont bold = base;
    bold.setBold(true);
    p.setFont(base);

    // Visible frames.
    int firstFrame = frames;
    int lastFrameV = -1;
    for (int s = std::max(0, sy / g.sheetHeight()); s < g.sheetCount(frames); ++s) {
        for (int r = 0; r < g.framesPerSheet; ++r) {
            const int f = s * g.framesPerSheet + r;
            if (f >= frames)
                break;
            const int y = yOfFrame(f);
            if (y + g.rowHeight < hh)
                continue;
            if (y > h)
                break;
            firstFrame = std::min(firstFrame, f);
            lastFrameV = std::max(lastFrameV, f);
        }
        if (yOfFrame(std::min(frames - 1, s * g.framesPerSheet)) > h)
            break;
    }

    p.save();
    p.setClipRect(QRect(kFrameColumnWidth, hh, std::max(0, w - kFrameColumnWidth), h - hh));

    // Row backgrounds.
    for (int f = firstFrame; f <= lastFrameV; ++f) {
        const int y = yOfFrame(f);
        const QRect row(kFrameColumnWidth, y, std::max(1, tableRight - kFrameColumnWidth), g.rowHeight);
        if ((f / g.fps) % 2 == 1)
            p.fillRect(row, tc.panelAlt);
        if (f == curFrame) {
            QColor a = tc.accent;
            a.setAlpha(46);
            p.fillRect(row, a);
        }
    }
    // Current layer column tint.
    {
        QColor a = tc.accent;
        a.setAlpha(16);
        for (const Column &c : cols)
            if (c.kind == Kind::Cel && c.layer == m_doc->currentLayerUid())
                p.fillRect(QRect(kFrameColumnWidth + c.x - sx, hh, c.w, h - hh), a);
    }
    // Selection.
    {
        QColor a = tc.accent;
        for (const Column &c : cols) {
            const int x = kFrameColumnWidth + c.x - sx;
            if (x > w || x + c.w < kFrameColumnWidth)
                continue;
            for (int f = firstFrame; f <= lastFrameV; ++f) {
                const bool selected = c.kind == Kind::Cel
                    ? m_doc->cellSelection().contains(c.layer, f)
                    : (m_kind == c.kind && f >= m_from && f <= m_to);
                if (!selected)
                    continue;
                const bool cursor = f == curFrame && (m_kind == c.kind)
                    && (c.kind != Kind::Cel || c.layer == m_layer);
                a.setAlpha(cursor ? 120 : 72);
                p.fillRect(QRect(x, yOfFrame(f), c.w - 1, g.rowHeight), a);
            }
        }
    }
    // Horizontal rules.
    for (int f = firstFrame; f <= lastFrameV; ++f) {
        const int y = yOfFrame(f);
        const int rule = g.ruleAt(f);
        p.setPen(QPen(rule == 2 ? colors.heavy : rule == 1 ? colors.rule : colors.grid,
            rule == 2 ? 2 : 1));
        p.drawLine(kFrameColumnWidth, y, tableRight, y);
    }
    // Column contents.
    for (const Column &c : cols) {
        const int x = kFrameColumnWidth + c.x - sx;
        if (x > w || x + c.w < kFrameColumnWidth)
            continue;
        auto rowRect = [&](int f) { return QRect(x, yOfFrame(f), c.w, g.rowHeight); };
        p.setFont(base);
        if (c.kind == Kind::Cel) {
            const Layer *l = cachedLayer(c.layer);
            if (!l)
                continue;
            const bool dim = !l->visible;
            for (int f = firstFrame; f <= lastFrameV; ++f)
                paintCelCell(p, *l, f, QRect(x, yOfFrame(f), c.w - 1, g.rowHeight - 1), colors, dim);
            for (const InbetweenChart &ch : l->charts)
                paintChart(p, *l, ch, x + c.w - kCelNoteWidth - kCelChartWidth, rowRect, colors, dim);
        } else if (c.kind == Kind::Dialogue) {
            for (const DialogueEntry &d : scene.timesheet.dialogue) {
                // Split into segments at sheet boundaries so the box never covers a header.
                int a = std::max(d.start, firstFrame);
                const int b = std::min(d.end, lastFrameV);
                while (a <= b) {
                    const int segEnd = std::min(b, (g.sheetOf(a) + 1) * g.framesPerSheet - 1);
                    paintDialogue(p, d, a, segEnd, x, c.w, rowRect, colors);
                    a = segEnd + 1;
                }
            }
        } else {
            const QMap<int, QString> &m
                = c.kind == Kind::Camera ? scene.timesheet.cameraNotes : scene.timesheet.memos;
            p.setPen(tc.text);
            for (int f = firstFrame; f <= lastFrameV; ++f) {
                const auto it = m.constFind(f);
                if (it == m.constEnd())
                    continue;
                p.drawText(QRect(x + 6, yOfFrame(f), c.w - 10, g.rowHeight),
                    Qt::AlignVCenter | Qt::AlignLeft,
                    p.fontMetrics().elidedText(it.value(), Qt::ElideRight, c.w - 12));
            }
        }
    }
    // Vertical column lines.
    p.setPen(QPen(colors.rule, 1));
    for (const Column &c : cols) {
        const int x = kFrameColumnWidth + c.x - sx;
        p.drawLine(x, hh, x, h);
    }
    p.drawLine(tableRight, hh, tableRight, h);

    // Sheet headers.
    for (int s = std::max(0, sy / g.sheetHeight()); s < g.sheetCount(frames); ++s) {
        const int y = hh + s * g.sheetHeight() - sy;
        if (y > h)
            break;
        if (y + g.sheetHeaderHeight < hh)
            continue;
        const QRect r(kFrameColumnWidth, y, std::max(1, tableRight - kFrameColumnWidth),
            g.sheetHeaderHeight);
        p.fillRect(r, tc.window);
        p.setPen(colors.heavy);
        p.drawLine(r.left(), r.bottom(), r.right(), r.bottom());
        p.setFont(bold);
        p.setPen(tc.text);
        const int start = s * g.framesPerSheet;
        const int end = std::min(frames, start + g.framesPerSheet) - 1;
        p.drawText(r.adjusted(sx > 0 ? sx + 8 : 8, 0, 0, 0), Qt::AlignVCenter | Qt::AlignLeft,
            tr("SHEET %1 / %2").arg(s + 1).arg(g.sheetCount(frames)));
        QString info = tr("%1 – %2").arg(secondsFramesLabel(start, g.fps), secondsFramesLabel(end + 1, g.fps));
        if (!scene.cut.cut.isEmpty())
            info.prepend(tr("C.%1   ").arg(scene.cut.cut));
        p.setFont(base);
        p.setPen(tc.textDim);
        p.drawText(r.adjusted(0, 0, -8, 0), Qt::AlignVCenter | Qt::AlignRight, info);
    }
    p.restore();

    // Frame number column (sticky left).
    p.save();
    p.setClipRect(QRect(0, hh, kFrameColumnWidth, h - hh));
    p.fillRect(QRect(0, hh, kFrameColumnWidth, h - hh), tc.panelAlt);
    for (int s = std::max(0, sy / g.sheetHeight()); s < g.sheetCount(frames); ++s) {
        const int y = hh + s * g.sheetHeight() - sy;
        if (y > h)
            break;
        p.fillRect(QRect(0, y, kFrameColumnWidth, g.sheetHeaderHeight), tc.window);
    }
    for (int f = firstFrame; f <= lastFrameV; ++f) {
        const int y = yOfFrame(f);
        const QRect cell(0, y, kFrameColumnWidth - 1, g.rowHeight);
        const int rule = g.ruleAt(f);
        if (f == curFrame)
            p.fillRect(cell, tc.accent);
        p.setPen(QPen(rule == 2 ? colors.heavy : rule == 1 ? colors.rule : colors.grid,
            rule == 2 ? 2 : 1));
        p.drawLine(0, y, kFrameColumnWidth, y);
        p.setFont(rule == 2 ? bold : base);
        p.setPen(f == curFrame ? tc.accentText : (rule > 0 ? tc.text : tc.textDim));
        p.drawText(cell.adjusted(0, 0, -7, 0), Qt::AlignVCenter | Qt::AlignRight,
            QString::number(f + 1));
        if (g.isSecondStart(f)) {
            p.setFont(bold);
            p.setPen(f == curFrame ? tc.accentText : tc.accent);
            p.drawText(cell.adjusted(7, 0, 0, 0), Qt::AlignVCenter | Qt::AlignLeft,
                secondsFramesLabel(f, g.fps));
        }
    }
    p.restore();
    p.setPen(colors.rule);
    p.drawLine(kFrameColumnWidth - 1, hh, kFrameColumnWidth - 1, h);

    // Column headers (sticky top).
    p.save();
    p.setClipRect(QRect(0, 0, w, hh));
    p.fillRect(QRect(0, 0, w, hh), tc.panelAlt);
    for (const Column &c : cols) {
        const int x = kFrameColumnWidth + c.x - sx;
        if (x > w || x + c.w < kFrameColumnWidth)
            continue;
        const QRect r(x, 0, c.w, hh);
        QString top;
        QString bottom;
        QColor topColor = tc.text;
        const Layer *l = c.kind == Kind::Cel ? cachedLayer(c.layer) : nullptr;
        switch (c.kind) {
        case Kind::Dialogue:
            top = QStringLiteral("セリフ");
            bottom = tr("Dialogue");
            break;
        case Kind::Camera:
            top = QStringLiteral("カメラ");
            bottom = tr("Camera");
            break;
        case Kind::Memo:
            top = QStringLiteral("メモ");
            bottom = tr("Memo");
            break;
        case Kind::Cel:
            top = celLetter(c.celIndex);
            bottom = l ? l->name : QString();
            if (l && !l->visible)
                topColor = tc.textDim;
            break;
        }
        if (c.kind == Kind::Cel && c.layer == m_doc->currentLayerUid()) {
            QColor a = tc.accent;
            a.setAlpha(60);
            p.fillRect(r, a);
        }
        if (l && l->tagColor.isValid())
            p.fillRect(QRect(x, hh - 3, c.w, 3), l->tagColor);
        QFont tf = bold;
        if (c.kind == Kind::Cel)
            tf.setPixelSize(16);
        p.setFont(tf);
        p.setPen(topColor);
        p.drawText(QRect(x + 4, 4, c.w - 8, 22), Qt::AlignCenter, top);
        p.setFont(base);
        p.setPen(tc.textDim);
        p.drawText(QRect(x + 4, 25, c.w - 8, 16), Qt::AlignCenter,
            p.fontMetrics().elidedText(bottom, Qt::ElideRight, c.w - 12));
        p.setPen(colors.rule);
        p.drawLine(x, 0, x, hh);
    }
    p.setPen(colors.rule);
    p.drawLine(tableRight, 0, tableRight, hh);
    p.drawLine(0, hh - 1, w, hh - 1);
    p.fillRect(QRect(0, 0, kFrameColumnWidth - 1, hh - 1), tc.panelAlt);
    p.setFont(base);
    p.setPen(tc.textDim);
    p.drawText(QRect(0, 0, kFrameColumnWidth - 1, hh - 1), Qt::AlignCenter,
        tr("%1 fps").arg(scene.fps, 0, 'g', 5));
    p.drawLine(kFrameColumnWidth - 1, 0, kFrameColumnWidth - 1, hh);
    p.restore();
}

// --- Panel ------------------------------------------------------------------------

TimesheetPanel::TimesheetPanel(const AppContext &ctx, QWidget *parent)
    : QWidget(parent)
    , m_ctx(ctx)
{
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    m_toolbar = new QWidget;
    m_toolbar->setFixedHeight(34);
    auto *bar = new QHBoxLayout(m_toolbar);
    bar->setContentsMargins(8, 4, 8, 4);
    bar->setSpacing(4);

    m_view = new TimesheetView(ctx.doc);

    auto *label = new QLabel(tr("Entry"));
    label->setEnabled(false);
    bar->addWidget(label);
    m_steps = new QButtonGroup(this);
    m_steps->setExclusive(true);
    for (int s = 1; s <= 3; ++s) {
        auto *b = new QToolButton;
        b->setText(tr("%1s").arg(s));
        b->setCheckable(true);
        b->setAutoRaise(true);
        b->setFixedHeight(26);
        b->setMinimumWidth(28);
        b->setToolTip(tr("Typing a drawing holds it for %1 frame(s) and moves down").arg(s));
        b->setChecked(s == 1);
        m_steps->addButton(b, s);
        bar->addWidget(b);
    }
    connect(m_steps, &QButtonGroup::idClicked, m_view, &TimesheetView::setStep);
    bar->addSpacing(8);

    auto makeButton = [&](const QString &iconName, const QString &tip) {
        auto *b = new QToolButton;
        b->setAutoRaise(true);
        b->setFixedSize(28, 26);
        b->setIconSize(QSize(18, 18));
        b->setToolTip(tip);
        b->setProperty("iconName", iconName);
        b->setIcon(icon(iconName));
        bar->addWidget(b);
        return b;
    };
    auto *mouth = makeButton(QStringLiteral("timesheet/mouth"), tr("Mouth shape"));
    mouth->setPopupMode(QToolButton::InstantPopup);
    auto *menu = new QMenu(mouth);
    const QStringList shapes = mouthShapes();
    for (int i = 0; i < shapes.size(); ++i) {
        const QString s = shapes[i];
        if (i == 3)
            menu->addSeparator();
        menu->addAction(s, m_view, [this, s]() { m_view->applyMouthShape(s); });
    }
    menu->addSeparator();
    menu->addAction(tr("Clear"), m_view, [this]() { m_view->applyMouthShape(QString()); });
    mouth->setMenu(menu);

    auto *chart = makeButton(QStringLiteral("timesheet/chart"), tr("Add in-between chart..."));
    connect(chart, &QToolButton::clicked, m_view, &TimesheetView::addChartDialog);
    auto *dlg = makeButton(QStringLiteral("timesheet/dialogue"), tr("Edit dialogue..."));
    connect(dlg, &QToolButton::clicked, this, [this]() {
        if (m_view->activeKind() != TimesheetView::Kind::Dialogue)
            m_view->select(TimesheetView::Kind::Dialogue, 0, m_view->selectionFrom(),
                m_view->selectionTo());
        m_view->editDialogue();
    });
    bar->addStretch(1);
    auto *pdf = makeButton(QStringLiteral("timesheet/pdf"), tr("Export timesheet as PDF..."));
    connect(pdf, &QToolButton::clicked, this, []() {
        if (QAction *a = ActionManager::instance()->action(QStringLiteral("timesheet.exportPdf")))
            a->trigger();
    });

    layout->addWidget(m_toolbar);
    layout->addWidget(m_view, 1);
    setFocusProxy(m_view);

    connect(ThemeNotifier::instance(), &ThemeNotifier::themeChanged, this,
        [this]() { refreshIcons(); });
}

void TimesheetPanel::refreshIcons()
{
    for (QToolButton *b : m_toolbar->findChildren<QToolButton *>()) {
        const QString n = b->property("iconName").toString();
        if (!n.isEmpty())
            b->setIcon(icon(n));
    }
}

WP_REGISTER_PANEL({ "timesheet", QT_TRANSLATE_NOOP("wp::Panels", "Timesheet"),
    Qt::LeftDockWidgetArea, false, 10, "left",
    [](const AppContext &ctx, QWidget *parent) -> QWidget * {
        return new TimesheetPanel(ctx, parent);
    } })

} // namespace wp
