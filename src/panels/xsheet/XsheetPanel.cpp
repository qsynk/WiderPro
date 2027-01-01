// Xsheet: the vertical exposure sheet.

#include "panels/xsheet/XsheetPanel.h"
#include "panels/timeline/CelClipboard.h"
#include "panels/timeline/CelThumbs.h"

#include "app/ActionManager.h"
#include "panels/CelPreview.h"
#include <QHelpEvent>
#include <QToolTip>
#include "app/Theme.h"
#include "core/CellOps.h"
#include "core/Document.h"
#include "widgets/KeyUtil.h"

#include <QContextMenuEvent>
#include <QFile>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMenu>
#include <QMouseEvent>
#include <QPaintEvent>
#include <QPainter>
#include <QPainterPath>
#include <QRegularExpression>
#include <QScrollBar>

#include <algorithm>
#include <cmath>

namespace wp {

namespace {

bool validName(const QString &s)
{
    static const QRegularExpression re(QStringLiteral("^[A-Za-z0-9_.\\-]+$"));
    return re.match(s).hasMatch();
}

QPixmap eyePixmap(bool visible, int size, qreal dpr)
{
    const QString name = visible ? QStringLiteral("actions/eye") : QStringLiteral("actions/eye-off");
    if (!QFile::exists(QStringLiteral(":/icons/%1.svg").arg(name)))
        return {};
    return icon(name).pixmap(QSize(size, size), dpr);
}

QColor withAlphaColor(QColor c, int alpha)
{
    c.setAlpha(alpha);
    return c;
}

} // namespace

XsheetPanel::XsheetPanel(const AppContext &ctx, QWidget *parent)
    : QAbstractScrollArea(parent)
    , m_doc(ctx.doc)
{
    viewport()->installEventFilter(this);
    m_thumbs = new CelThumbs(m_doc, this);
    connect(m_thumbs, &CelThumbs::ready, this, [this]() { viewport()->update(); });
    setFrameShape(QFrame::NoFrame);
    setFocusPolicy(Qt::StrongFocus);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    verticalScrollBar()->setSingleStep(kRowHeight);
    horizontalScrollBar()->setSingleStep(kColumnWidth / 2);

    auto refresh = [this]() {
        updateScrollBars();
        viewport()->update();
    };
    connect(m_doc, &Document::exposureChanged, this, refresh);
    connect(m_doc, &Document::layersChanged, this, [this, refresh]() {
        cancelEditor();
        refresh();
    });
    connect(m_doc, &Document::layerChanged, this, refresh);
    connect(m_doc, &Document::drawingChanged, this, refresh);
    connect(m_doc, &Document::documentReset, this, [this, refresh]() {
        cancelEditor();
        refresh();
    });
    connect(m_doc, &Document::sceneSettingsChanged, this, refresh);
    connect(m_doc, &Document::currentLayerChanged, this, refresh);
    connect(m_doc, &Document::cellSelectionChanged, this, refresh);
    connect(m_doc, &Document::currentFrameChanged, this, [this](int f) {
        ensureFrameVisible(f);
        viewport()->update();
    });
    connect(ThemeNotifier::instance(), &ThemeNotifier::themeChanged, this,
        [this]() { viewport()->update(); });
    updateScrollBars();
}

QVector<Layer *> XsheetPanel::columns() const
{
    return m_doc->scene().drawingLayers();
}

int XsheetPanel::columnCount() const
{
    return int(columns().size());
}

QPoint XsheetPanel::cellCenter(int column, int row) const
{
    return QPoint(kFrameColumnWidth + column * kColumnWidth + kColumnWidth / 2
            - horizontalScrollBar()->value(),
        kHeaderHeight + row * kRowHeight + kRowHeight / 2 - verticalScrollBar()->value());
}

void XsheetPanel::updateScrollBars()
{
    const int cols = columnCount();
    const int rows = m_doc->scene().frameCount;
    const int contentW = kFrameColumnWidth + cols * kColumnWidth;
    const int contentH = kHeaderHeight + rows * kRowHeight;
    horizontalScrollBar()->setRange(0, std::max(0, contentW - viewport()->width()));
    horizontalScrollBar()->setPageStep(viewport()->width());
    verticalScrollBar()->setRange(0, std::max(0, contentH - viewport()->height()));
    verticalScrollBar()->setPageStep(viewport()->height());
}

void XsheetPanel::resizeEvent(QResizeEvent *e)
{
    QAbstractScrollArea::resizeEvent(e);
    updateScrollBars();
    positionEditor();
}

void XsheetPanel::scrollContentsBy(int, int)
{
    viewport()->update();
    positionEditor();
}

void XsheetPanel::ensureFrameVisible(int frame)
{
    const int top = frame * kRowHeight;
    const int visibleH = std::max(0, viewport()->height() - kHeaderHeight);
    QScrollBar *sb = verticalScrollBar();
    if (top < sb->value())
        sb->setValue(top);
    else if (top + kRowHeight > sb->value() + visibleH)
        sb->setValue(top + kRowHeight - visibleH);
}

XsheetPanel::Hit XsheetPanel::hitTest(const QPoint &pos) const
{
    Hit h;
    const int cols = columnCount();
    const int x = pos.x() + horizontalScrollBar()->value();
    const int y = pos.y() + verticalScrollBar()->value();
    if (pos.x() < kFrameColumnWidth) {
        h.frameColumn = true;
    } else {
        const int c = (x - kFrameColumnWidth) / kColumnWidth;
        h.column = (c >= 0 && c < cols) ? c : -1;
    }
    if (pos.y() < kHeaderHeight) {
        h.row = -1;
        if (h.column >= 0)
            h.eye = ((x - kFrameColumnWidth) % kColumnWidth) < 20;
    } else {
        const int r = (y - kHeaderHeight) / kRowHeight;
        h.row = (r >= 0 && r < m_doc->scene().frameCount) ? r : -2;
    }
    return h;
}

void XsheetPanel::selectRange(int colA, int rowA, int colB, int rowB)
{
    const QVector<Layer *> cols = columns();
    if (cols.isEmpty())
        return;
    const int c0 = std::clamp(std::min(colA, colB), 0, int(cols.size()) - 1);
    const int c1 = std::clamp(std::max(colA, colB), 0, int(cols.size()) - 1);
    const int last = std::max(0, m_doc->scene().frameCount - 1);
    CellSelection sel;
    for (int c = c0; c <= c1; ++c)
        sel.layers.push_back(cols[c]->uid);
    sel.from = std::clamp(std::min(rowA, rowB), 0, last);
    sel.to = std::clamp(std::max(rowA, rowB), 0, last);
    m_doc->setCellSelection(sel);
}

QRect XsheetPanel::fillHandleRect() const
{
    const CellSelection &sel = m_doc->cellSelection();
    if (sel.isEmpty())
        return {};
    const QVector<Layer *> cols = columns();
    int lastCol = -1;
    for (Uid uid : sel.layers) {
        const Layer *l = m_doc->scene().findLayer(uid);
        if (!l || !l->isDrawingLayer())
            return {};
        for (int i = 0; i < cols.size(); ++i)
            if (cols[i]->uid == uid)
                lastCol = std::max(lastCol, i);
    }
    if (lastCol < 0)
        return {};
    const int x = kFrameColumnWidth + (lastCol + 1) * kColumnWidth - horizontalScrollBar()->value();
    const int y = kHeaderHeight + (sel.to + 1) * kRowHeight - verticalScrollBar()->value();
    const QRect r(x - 9, y - 9, 8, 8);
    const QRect cells(kFrameColumnWidth, kHeaderHeight, viewport()->width() - kFrameColumnWidth,
        viewport()->height() - kHeaderHeight);
    return cells.contains(r) ? r : QRect();
}

bool XsheetPanel::rippleEdgeAt(const QPoint &pos, Uid *layer, int *frame) const
{
    const Hit h = hitTest(pos);
    if (h.column < 0 || h.row < 0)
        return false;
    const Layer *l = columns().value(h.column);
    if (!l || !l->isDrawingLayer() || h.row >= l->exposure.size() || l->exposure[h.row].isEmpty())
        return false;
    const int end = l->exposureStart(h.row) + l->exposureLength(h.row) - 1;
    if (end != h.row)
        return false;
    const int edge = kHeaderHeight + (end + 1) * kRowHeight - verticalScrollBar()->value();
    if (pos.y() >= edge || edge - pos.y() > 3)
        return false;
    if (layer)
        *layer = l->uid;
    if (frame)
        *frame = h.row;
    return true;
}

void XsheetPanel::mousePressEvent(QMouseEvent *e)
{
    setFocus();
    commitEditor();
    if (e->button() == Qt::LeftButton
        && (e->modifiers() == Qt::NoModifier || e->modifiers() == Qt::ControlModifier)) {
        const QPoint pos = e->position().toPoint();
        if (fillHandleRect().contains(pos)) {
            m_drag = Drag::FillHandle;
            m_fillTo = m_doc->cellSelection().to;
            return;
        }
        if (rippleEdgeAt(pos, &m_rippleLayer, &m_rippleFrame)) {
            m_drag = Drag::RippleEdge;
            m_rippleEnd = m_rippleFrame;
            return;
        }
    }
    if (e->button() != Qt::LeftButton && e->button() != Qt::RightButton) {
        QAbstractScrollArea::mousePressEvent(e);
        return;
    }
    const Hit h = hitTest(e->position().toPoint());
    const QVector<Layer *> cols = columns();
    if (e->button() == Qt::RightButton) {
        // Right click inside the selection keeps it; elsewhere it selects the cell.
        if (h.column >= 0 && h.row >= 0) {
            Layer *l = cols[h.column];
            if (!m_doc->cellSelection().contains(l->uid, h.row)) {
                m_anchorCol = h.column;
                m_anchorRow = h.row;
                m_doc->setCurrentLayer(l->uid);
                m_doc->setCurrentFrame(h.row);
                selectRange(h.column, h.row, h.column, h.row);
            }
        }
        return;
    }
    if (h.row == -1 && h.column >= 0) { // Header
        Layer *l = cols[h.column];
        if (h.eye) {
            const bool v = !l->visible;
            m_doc->modifyLayer(l->uid, tr("Toggle Visibility"), [v](Layer &ly) { ly.visible = v; });
        }
        m_doc->setCurrentLayer(l->uid);
        return;
    }
    if (h.frameColumn && h.row >= 0) { // Frame number: whole row
        m_doc->setCurrentFrame(h.row);
        m_anchorRow = h.row;
        if (!cols.isEmpty())
            selectRange(0, h.row, int(cols.size()) - 1, h.row);
        return;
    }
    if (h.column >= 0 && h.row >= 0) {
        Layer *l = cols[h.column];
        if ((e->modifiers() & Qt::ShiftModifier) && m_anchorCol >= 0) {
            selectRange(m_anchorCol, m_anchorRow, h.column, h.row);
        } else {
            m_anchorCol = h.column;
            m_anchorRow = h.row;
            selectRange(h.column, h.row, h.column, h.row);
        }
        m_doc->setCurrentLayer(l->uid);
        m_doc->setCurrentFrame(h.row);
        m_dragging = true;
    }
}

void XsheetPanel::mouseMoveEvent(QMouseEvent *e)
{
    const QPoint p = e->position().toPoint();
    if (m_drag != Drag::None) {
        const int last = std::max(0, m_doc->scene().frameCount - 1);
        const int row = std::clamp(
            (p.y() + verticalScrollBar()->value() - kHeaderHeight) / kRowHeight, 0, last);
        if (m_drag == Drag::FillHandle) {
            if (row != m_fillTo) {
                m_fillTo = row;
                viewport()->update();
            }
        } else {
            const Layer *l = m_doc->scene().findLayer(m_rippleLayer);
            const int start
                = l && m_rippleFrame < l->exposure.size() ? l->exposureStart(m_rippleFrame) : 0;
            const int end = std::max(start, row);
            if (end != m_rippleEnd) {
                m_rippleEnd = end;
                viewport()->update();
            }
        }
        return;
    }
    if (!m_dragging) {
        if (fillHandleRect().contains(p))
            viewport()->setCursor(Qt::CrossCursor);
        else if (rippleEdgeAt(p, nullptr, nullptr))
            viewport()->setCursor(Qt::SizeVerCursor);
        else
            viewport()->unsetCursor();
        return;
    }
    const int cols = columnCount();
    if (cols == 0)
        return;
    const int x = p.x() + horizontalScrollBar()->value();
    const int y = p.y() + verticalScrollBar()->value();
    const int c = std::clamp((x - kFrameColumnWidth) / kColumnWidth, 0, cols - 1);
    const int r = std::clamp(
        (y - kHeaderHeight) / kRowHeight, 0, std::max(0, m_doc->scene().frameCount - 1));
    selectRange(m_anchorCol, m_anchorRow, c, r);
    // Autoscroll while dragging past the edges.
    if (p.y() > viewport()->height() - 4)
        verticalScrollBar()->setValue(verticalScrollBar()->value() + kRowHeight);
    else if (p.y() < kHeaderHeight + 4)
        verticalScrollBar()->setValue(verticalScrollBar()->value() - kRowHeight);
}

void XsheetPanel::mouseReleaseEvent(QMouseEvent *e)
{
    const Drag drag = m_drag;
    m_drag = Drag::None;
    if (drag == Drag::RippleEdge) {
        m_doc->rippleCel(m_rippleLayer, m_rippleFrame, m_rippleEnd,
            bool(e->modifiers() & Qt::ControlModifier));
        viewport()->update();
    } else if (drag == Drag::FillHandle) {
        const CellSelection sel = m_doc->cellSelection();
        if (!sel.isEmpty() && m_fillTo != sel.to) {
            QVector<Uid> todo;
            for (Uid uid : sel.layers)
                if (const Layer *l = m_doc->scene().findLayer(uid);
                    l && !l->isEffectivelyLocked()
                    && fillCellPattern(l->exposure, sel.from, sel.to, m_fillTo) != l->exposure)
                    todo << uid;
            if (todo.size() > 1)
                m_doc->beginMacro(tr("Fill Cells"));
            for (Uid uid : todo)
                m_doc->fillCellPattern(uid, sel.from, sel.to, m_fillTo);
            if (todo.size() > 1)
                m_doc->endMacro();
            CellSelection ns = sel;
            ns.to = std::max(ns.from, m_fillTo);
            m_doc->setCellSelection(ns);
        }
        viewport()->update();
    }
    m_dragging = false;
    e->accept();
}

bool XsheetPanel::editableCell(Layer *layer) const
{
    return layer && layer->isDrawingLayer() && !layer->isEffectivelyLocked();
}

bool XsheetPanel::event(QEvent *e)
{
    if (e->type() == QEvent::ShortcutOverride) {
        auto *ke = static_cast<QKeyEvent *>(e);
        const Qt::KeyboardModifiers mods = ke->modifiers() & ~Qt::KeypadModifier;
        const int k = ke->key();
        const bool plain = (mods & ~Qt::ShiftModifier) == Qt::NoModifier;
        if (ke->matches(QKeySequence::Copy) || ke->matches(QKeySequence::Cut)
            || ke->matches(QKeySequence::Paste)
            || (mods == Qt::ControlModifier && k == Qt::Key_D)) {
            e->accept();
            return true;
        }
        if (!isPlainKey(ke))
            return QAbstractScrollArea::event(e);
        if (k == Qt::Key_Delete || k == Qt::Key_Backspace || k == Qt::Key_Return
            || k == Qt::Key_Enter
            || (plain && !ke->text().isEmpty() && ke->text().at(0).isLetterOrNumber())) {
            e->accept();
            return true;
        }
    }
    return QAbstractScrollArea::event(e);
}

bool XsheetPanel::eventFilter(QObject *watched, QEvent *e)
{
    if (watched == viewport() && e->type() == QEvent::ToolTip && m_doc) {
        const auto *help = static_cast<QHelpEvent *>(e);
        const Hit hit = hitTest(help->pos());
        const auto text = celPreview(m_doc->scene(), columns().value(hit.column), hit.row);
        QToolTip::showText(help->globalPos(), text, viewport());
        return true;
    }
    if (watched == m_editor && m_editor) {
        if (e->type() == QEvent::KeyPress) {
            const int k = static_cast<QKeyEvent *>(e)->key();
            if (k == Qt::Key_Escape) {
                cancelEditor();
                return true;
            }
            if (k == Qt::Key_Return || k == Qt::Key_Enter) {
                commitEditor(); // Consume so the sheet does not reopen the editor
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
            commitEditor();
            return false;
        }
    }
    return QAbstractScrollArea::eventFilter(watched, e);
}

void XsheetPanel::keyPressEvent(QKeyEvent *e)
{
    const bool copy = e->matches(QKeySequence::Copy), cut = e->matches(QKeySequence::Cut);
    if (copy || cut) {
        const CellSelection cells = m_doc->effectiveCellSelection();
        if (copy)
            cels::setClipboard(cels::copy(*m_doc, cells));
        else
            cels::cut(*m_doc, cells);
        return;
    }
    if (e->matches(QKeySequence::Paste)) {
        cels::pasteClipboard(*m_doc);
        return;
    }
    if (e->modifiers() == Qt::ControlModifier && e->key() == Qt::Key_D) {
        cels::duplicate(*m_doc, m_doc->effectiveCellSelection());
        return;
    }
    const int k = e->key();
    const Qt::KeyboardModifiers mods = e->modifiers() & ~Qt::KeypadModifier;
    if (k == Qt::Key_Delete || k == Qt::Key_Backspace) {
        deleteSelection();
        return;
    }
    if (k == Qt::Key_Return || k == Qt::Key_Enter) {
        Layer *l = m_doc->currentLayer();
        startEdit(l ? l->drawingNameAt(m_doc->currentFrame()) : QString());
        return;
    }
    if (k == Qt::Key_Up || k == Qt::Key_Down) {
        const int f = std::clamp(m_doc->currentFrame() + (k == Qt::Key_Up ? -1 : 1), 0,
            std::max(0, m_doc->scene().frameCount - 1));
        const int col = std::max(0, int(columns().indexOf(m_doc->currentLayer())));
        m_doc->setCurrentFrame(f);
        m_anchorCol = col;
        m_anchorRow = f;
        selectRange(col, f, col, f);
        return;
    }
    if ((mods & ~Qt::ShiftModifier) == Qt::NoModifier && !e->text().isEmpty()
        && e->text().at(0).isLetterOrNumber()) {
        startEdit(e->text());
        return;
    }
    QAbstractScrollArea::keyPressEvent(e);
}

void XsheetPanel::startEdit(const QString &initial)
{
    Layer *l = m_doc->currentLayer();
    if (!editableCell(l))
        return;
    const int col = int(columns().indexOf(l));
    if (col < 0)
        return;
    cancelEditor();
    m_editColumn = col;
    m_editRow = m_doc->currentFrame();
    ensureFrameVisible(m_editRow);
    m_editor = new QLineEdit(viewport());
    m_editor->setFrame(false);
    m_editor->setMaxLength(32);
    m_editor->setText(initial);
    m_editor->setStyleSheet(QStringLiteral("QLineEdit { padding: 0 4px; }"));
    m_editor->installEventFilter(this);
    positionEditor();
    m_editor->show();
    m_editor->setFocus();
    m_editor->end(false);
}

bool XsheetPanel::isEditing() const
{
    return m_editor != nullptr;
}

void XsheetPanel::positionEditor()
{
    if (!m_editor)
        return;
    const QPoint c = cellCenter(m_editColumn, m_editRow);
    m_editor->setGeometry(
        c.x() - kColumnWidth / 2 + 1, c.y() - kRowHeight / 2, kColumnWidth - 1, kRowHeight);
}

void XsheetPanel::commitEditor()
{
    if (!m_editor)
        return;
    QLineEdit *ed = m_editor;
    m_editor = nullptr; // Prevents re-entry through the focus-out filter
    const bool hadFocus = ed->hasFocus(); // False when ended by a click elsewhere (focus-out)
    const QString text = ed->text().trimmed();
    ed->hide();
    ed->deleteLater();
    if (hadFocus)
        setFocus();
    if (!text.isEmpty())
        enterDrawing(text);
}

void XsheetPanel::cancelEditor()
{
    if (!m_editor)
        return;
    QLineEdit *ed = m_editor;
    m_editor = nullptr;
    const bool hadFocus = ed->hasFocus();
    ed->hide();
    ed->deleteLater();
    if (hadFocus)
        setFocus();
}

bool XsheetPanel::enterDrawing(const QString &rawName)
{
    const QString name = rawName.trimmed();
    if (!validName(name))
        return false;
    const CellSelection sel = m_doc->effectiveCellSelection();
    Layer *cur = m_doc->currentLayer();
    if (sel.isEmpty() || !cur)
        return false;
    // Prefer the current layer when it is part of the selection.
    const Uid uid = sel.layers.contains(cur->uid) ? cur->uid : sel.layers.first();
    Layer *l = m_doc->scene().findLayer(uid);
    if (!editableCell(l))
        return false;
    m_doc->beginMacro(tr("Expose Drawing"));
    if (!l->findDrawing(name)) {
        Drawing d;
        d.name = name;
        m_doc->setDrawing(uid, d, tr("New Drawing"));
    }
    m_doc->exposeDrawing(uid, sel.from, sel.to, name);
    m_doc->endMacro();

    const int next = std::min(sel.to + 1, std::max(0, m_doc->scene().frameCount - 1));
    const int col = std::max(0, int(columns().indexOf(m_doc->scene().findLayer(uid))));
    m_anchorCol = col;
    m_anchorRow = next;
    m_doc->setCurrentLayer(uid);
    m_doc->setCurrentFrame(next);
    selectRange(col, next, col, next);
    return true;
}

void XsheetPanel::deleteSelection()
{
    const CellSelection sel = m_doc->effectiveCellSelection();
    if (sel.isEmpty())
        return;
    m_doc->beginMacro(tr("Clear Cells"));
    for (Uid uid : sel.layers) {
        Layer *l = m_doc->scene().findLayer(uid);
        if (editableCell(l))
            m_doc->clearCells(uid, sel.from, sel.to);
    }
    m_doc->endMacro();
}

void XsheetPanel::contextMenuEvent(QContextMenuEvent *e)
{
    const Hit h = hitTest(e->pos());
    if (h.column < 0 || h.row < 0)
        return;
    // nullptr entries are separators.
    static const char *const ids[] = { "timeline.cutCels", "timeline.copyCels",
        "timeline.pasteCels", "timeline.duplicateCels", "timeline.deleteCels", nullptr,
        "timeline.extendExposure", "timeline.increase",
        "timeline.decrease", nullptr, "timeline.on1s", "timeline.on2s", "timeline.on3s",
        "timeline.on4s", nullptr, "timeline.insertCell", "timeline.clearCells", "timeline.cycle", nullptr, "drawing.new", "drawing.duplicate",
        "drawing.markKey", "drawing.markBreakdown", "drawing.markInBetween",
        "drawing.markRetake", "drawing.clearRetake", nullptr, "timeline.cellReverse",
        "timeline.cellRandom", "timeline.cellAutoexpose", "timeline.cellRollUp",
        "timeline.cellRollDown", "timeline.cellEach2", "timeline.cellEach3", "timeline.cellEach4",
        "timeline.cellResetStep" };
    QMenu menu(this);
    bool lastSep = true;
    for (const char *id : ids) {
        if (!id) {
            if (!lastSep)
                menu.addSeparator();
            lastSep = true;
            continue;
        }
        if (QAction *a = ActionManager::instance()->action(QString::fromLatin1(id))) {
            menu.addAction(a);
            lastSep = false;
        }
    }
    if (!menu.isEmpty())
        menu.exec(e->globalPos());
}

void XsheetPanel::paintEvent(QPaintEvent *)
{
    const ThemeColors &c = Theme::colors();
    QPainter p(viewport());
    p.fillRect(viewport()->rect(), c.panel);

    const QVector<Layer *> cols = columns();
    const int frames = m_doc->scene().frameCount;
    const int sx = horizontalScrollBar()->value();
    const int sy = verticalScrollBar()->value();
    const int w = viewport()->width();
    const int h = viewport()->height();
    const int curFrame = m_doc->currentFrame();
    const Uid curLayer = m_doc->currentLayerUid();
    const CellSelection &sel = m_doc->cellSelection();

    const int firstRow = std::max(0, sy / kRowHeight);
    const int lastRow = std::min(frames - 1, (sy + h) / kRowHeight);
    const int firstCol = std::max(0, sx / kColumnWidth - 1);
    const int lastCol = std::min(int(cols.size()) - 1, (sx + w) / kColumnWidth);

    QFont f = font();
    f.setPixelSize(11);
    p.setFont(f);
    QFont bold = f;
    bold.setBold(true);
    QColor grid = c.border;
    grid.setAlpha(110);

    // Seconds take turns in two shades, as on the timeline.
    const int second = std::max(1, int(std::lround(m_doc->scene().fps)));
    for (int r = firstRow; r <= lastRow; ++r) {
        const int y = kHeaderHeight + r * kRowHeight - sy;
        const QRect rowRect(kFrameColumnWidth - sx, y,
            std::max(1, int(cols.size())) * kColumnWidth, kRowHeight);
        p.fillRect(rowRect, (r / second) % 2 ? c.panel : c.panelAlt);
        if (r == curFrame) {
            QColor a = c.accent;
            a.setAlpha(40);
            p.fillRect(rowRect, a);
        }
        p.setPen((r + 1) % second == 0 ? c.border : c.window);
        p.drawLine(rowRect.left(), y + kRowHeight - 1, rowRect.right(), y + kRowHeight - 1);
    }
    // Cels: one rounded block each, with its picture, number and length.
    const QColor ink = c.exposure.lightness() < 128 ? QColor(236, 238, 242) : QColor(30, 30, 32);
    for (int ci = firstCol; ci <= lastCol && ci >= 0; ++ci) {
        Layer *l = cols[ci];
        const int x = kFrameColumnWidth + ci * kColumnWidth - sx;
        p.setPen(c.window);
        p.drawLine(x + kColumnWidth - 1, kHeaderHeight, x + kColumnWidth - 1, h);
        const int size = int(l->exposure.size());
        for (int r = firstRow; r <= lastRow && r < size;) {
            const QString name = l->exposure[r];
            if (name.isEmpty()) {
                ++r;
                continue;
            }
            const int from = l->exposureStart(r);
            const int to = from + l->exposureLength(r) - 1;
            r = to + 1;
            const QRectF block(x + 3, kHeaderHeight + from * kRowHeight - sy + 1,
                kColumnWidth - 7, (to - from + 1) * kRowHeight - 3);
            QPainterPath shape;
            shape.addRoundedRect(block, 4, 4);
            p.setRenderHint(QPainter::Antialiasing);
            p.setOpacity(l->visible ? 1.0 : 0.5);
            p.fillPath(shape, c.exposure);
            const Drawing *d = l->findDrawing(name);
            const QRectF first(block.left(), block.top(), block.width(), kRowHeight - 3);
            const QSize picture(24, kRowHeight - 3);
            const QPixmap pm = m_thumbs->get(l, name, picture);
            const QRectF where(first.topLeft(), picture);
            p.save();
            p.setClipPath(shape, Qt::IntersectClip);
            p.fillRect(where, QColor(250, 250, 249));
            if (!pm.isNull())
                p.drawPixmap(where, pm, QRectF(QPointF(0, 0), QSizeF(pm.size())));
            // Key, breakdown and in-between as a coloured edge.
            if (d && d->mark != DrawingMark::None)
                p.fillRect(QRectF(block.right() - 3, block.top(), 3, block.height()),
                    d->mark == DrawingMark::Key             ? c.accent
                        : d->mark == DrawingMark::Breakdown ? c.keyframe
                                                            : c.textDim);
            p.restore();
            p.setFont(bold);
            p.setPen(ink);
            p.drawText(first.adjusted(picture.width() + 5, 0, -12, 0),
                Qt::AlignVCenter | Qt::AlignLeft,
                p.fontMetrics().elidedText(name, Qt::ElideRight, int(first.width()) - 40));
            p.setFont(f);
            if (d && d->retake) {
                p.setPen(QColor(210, 40, 60));
                p.drawText(first.adjusted(0, 0, -4, 0), Qt::AlignVCenter | Qt::AlignRight,
                    QStringLiteral("R"));
            }
            if (to > from) {
                QColor faint = ink;
                faint.setAlpha(120);
                p.setPen(faint);
                const QRectF last(block.left(), block.bottom() - kRowHeight + 3, block.width(),
                    kRowHeight - 3);
                p.drawText(last.adjusted(0, 0, -5, 0), Qt::AlignVCenter | Qt::AlignRight,
                    QString::number(to - from + 1));
                const double end = to - from > 1 ? last.top() : last.center().y();
                p.drawLine(QPointF(block.center().x(), first.bottom() + 2),
                    QPointF(block.center().x(), end - 1));
            }
            p.setOpacity(1.0);
            p.setRenderHint(QPainter::Antialiasing, false);
        }
        for (int r = firstRow; r <= lastRow; ++r)
            if (sel.contains(l->uid, r)) {
                QColor a = c.accent;
                a.setAlpha(r == curFrame && l->uid == curLayer ? 110 : 70);
                p.fillRect(
                    QRect(x, kHeaderHeight + r * kRowHeight - sy, kColumnWidth - 1, kRowHeight - 1),
                    a);
            }
    }

    // Fill handle and ripple edge feedback
    if (const QRect fh = fillHandleRect(); !fh.isEmpty()) {
        p.setPen(QPen(c.panel, 1));
        p.setBrush(c.accent);
        p.drawRect(fh);
        if (m_drag == Drag::FillHandle && m_fillTo > sel.to) {
            for (Uid uid : sel.layers) {
                const int ci = int(cols.indexOf(m_doc->scene().findLayer(uid)));
                if (ci < 0)
                    continue;
                p.setPen(QPen(c.accent, 1, Qt::DashLine));
                p.setBrush(withAlphaColor(c.accent, 30));
                p.drawRect(QRect(kFrameColumnWidth + ci * kColumnWidth - sx,
                    kHeaderHeight + (sel.to + 1) * kRowHeight - sy, kColumnWidth - 2,
                    (m_fillTo - sel.to) * kRowHeight - 1));
            }
        }
    }
    if (m_drag == Drag::RippleEdge) {
        const int ci = int(cols.indexOf(m_doc->scene().findLayer(m_rippleLayer)));
        if (ci >= 0) {
            const int x = kFrameColumnWidth + ci * kColumnWidth - sx;
            const int y = kHeaderHeight + (m_rippleEnd + 1) * kRowHeight - sy;
            p.setPen(QPen(c.accent, 2));
            p.drawLine(x, y - 1, x + kColumnWidth - 2, y - 1);
        }
    }

    // Frame number column (sticky left)
    p.fillRect(QRect(0, kHeaderHeight, kFrameColumnWidth, h), c.panelAlt);
    for (int r = firstRow; r <= lastRow; ++r) {
        const int y = kHeaderHeight + r * kRowHeight - sy;
        const QRect cell(0, y, kFrameColumnWidth - 1, kRowHeight);
        if (r == curFrame) {
            p.setRenderHint(QPainter::Antialiasing);
            p.setPen(Qt::NoPen);
            p.setBrush(c.accent);
            p.drawRoundedRect(QRectF(cell).adjusted(3, 2, -2, -2), 4, 4);
            p.setRenderHint(QPainter::Antialiasing, false);
        }
        p.setFont(r % second == 0 ? bold : f);
        p.setPen(r == curFrame ? c.accentText : (r % 4 == 0 ? c.text : c.textDim));
        p.drawText(
            cell.adjusted(0, 0, -6, 0), Qt::AlignVCenter | Qt::AlignRight, QString::number(r + 1));
    }
    p.setPen(c.border);
    p.drawLine(kFrameColumnWidth - 1, kHeaderHeight, kFrameColumnWidth - 1, h);

    // Header (sticky top)
    p.setFont(bold);
    p.fillRect(QRect(0, 0, w, kHeaderHeight), c.panelAlt);
    for (int ci = firstCol; ci <= lastCol && ci >= 0; ++ci) {
        Layer *l = cols[ci];
        const int x = kFrameColumnWidth + ci * kColumnWidth - sx;
        const QRect hr(x, 0, kColumnWidth - 1, kHeaderHeight - 1);
        if (l->uid == curLayer) {
            QColor a = c.accent;
            a.setAlpha(70);
            p.fillRect(hr, a);
        }
        if (l->tagColor.isValid())
            p.fillRect(QRect(x, kHeaderHeight - 4, kColumnWidth - 1, 3), l->tagColor);
        const QPixmap eye = eyePixmap(l->visible, 12, devicePixelRatioF());
        if (!eye.isNull()) {
            p.drawPixmap(QRect(x + 4, 6, 12, 12), eye);
        } else {
            p.setPen(l->visible ? c.text : c.textDim);
            p.drawText(QRect(x + 3, 0, 14, kHeaderHeight - 4), Qt::AlignCenter,
                l->visible ? QStringLiteral("o") : QStringLiteral("-"));
        }
        p.setPen(l->visible ? c.text : c.textDim);
        p.drawText(QRect(x + 20, 0, kColumnWidth - 24, kHeaderHeight - 4),
            Qt::AlignVCenter | Qt::AlignLeft,
            p.fontMetrics().elidedText(l->name, Qt::ElideRight, kColumnWidth - 26));
        p.setPen(grid);
        p.drawLine(x + kColumnWidth - 1, 0, x + kColumnWidth - 1, kHeaderHeight);
    }
    p.setPen(c.border);
    p.drawLine(0, kHeaderHeight - 1, w, kHeaderHeight - 1);
    p.fillRect(QRect(0, 0, kFrameColumnWidth - 1, kHeaderHeight - 1), c.panelAlt);
    p.drawLine(kFrameColumnWidth - 1, 0, kFrameColumnWidth - 1, kHeaderHeight);
}

WP_REGISTER_PANEL({ "xsheet", QT_TRANSLATE_NOOP("wp::Panels", "Xsheet"), Qt::BottomDockWidgetArea,
    false, 20, "bottom", [](const AppContext &ctx, QWidget *parent) -> QWidget * {
        return new XsheetPanel(ctx, parent);
    } })

} // namespace wp
