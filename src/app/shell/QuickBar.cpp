#include "app/shell/QuickBar.h"

#include "app/Theme.h"
#include "app/shell/BarCustomiser.h"
#include "canvas/CanvasView.h"
#include "core/Document.h"
#include "tools/ToolManager.h"
#include "widgets/kit/InlineEdit.h"
#include "widgets/kit/Kit.h"
#include "widgets/kit/Tips.h"

#include <QAction>
#include <QHBoxLayout>
#include <QLocale>
#include <QMouseEvent>
#include <QPainter>
#include <QUndoStack>

#include <algorithm>
#include <cmath>

namespace wp {

// ---- ThinSlider ----------------------------------------------------------------------

ThinSlider::ThinSlider(const QString &iconName, const QString &tip, QWidget *parent)
    : QWidget(parent)
    , m_iconName(iconName)
{
    setToolTip(tip);
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
}

void ThinSlider::setRange(double min, double max, double gamma)
{
    m_min = min;
    m_max = std::max(min + 1e-9, max);
    m_gamma = gamma;
    m_value = std::clamp(m_value, m_min, m_max);
    update();
}

void ThinSlider::setValue(double value)
{
    m_value = std::clamp(value, m_min, m_max);
    update();
}

void ThinSlider::setCompact(int level)
{
    if (level == m_compact)
        return;
    m_compact = level;
    updateGeometry();
    update();
}

QSize ThinSlider::sizeHint() const
{
    const int track = m_compact == 0 ? 112 : m_compact == 1 ? 56 : 0;
    return QSize(kit::px(24) + kit::px(track) + kit::px(48), kit::px(30));
}

QSize ThinSlider::minimumSizeHint() const
{
    return sizeHint(); // Never pressed into itself
}

QRectF ThinSlider::groove() const
{
    const double h = kit::px(6);
    return QRectF(kit::px(26), (height() - h) / 2, width() - kit::px(26) - kit::px(50), h);
}

QRect ThinSlider::number() const
{
    return QRect(width() - kit::px(44), 0, kit::px(44), height());
}

void ThinSlider::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const ThemeColors &c = Theme::colors();
    const int s = kit::px(16);
    icon(m_iconName)
        .paint(&p, QRect(kit::px(4), (height() - s) / 2, s, s), Qt::AlignCenter,
            isEnabled() ? QIcon::Normal : QIcon::Disabled);
    const QRectF g = groove();
    const double t = std::pow((m_value - m_min) / (m_max - m_min), 1.0 / m_gamma);
    const bool track = g.width() >= kit::px(20);
    p.setPen(Qt::NoPen);
    p.setBrush(c.border);
    if (track)
        p.drawRoundedRect(g, g.height() / 2, g.height() / 2);
    if (track && isEnabled()) {
        const double x = g.left() + g.width() * t;
        p.setBrush(c.accent);
        p.drawRoundedRect(
            QRectF(g.left(), g.top(), x - g.left(), g.height()), g.height() / 2, g.height() / 2);
        p.setBrush(c.accent);
        p.setPen(QPen(c.window, 1.5));
        const double r = kit::px(6.5);
        p.drawEllipse(QPointF(x, g.center().y()), r, r);
    }
    const int decimals = m_value < 10 ? m_decimals : 0;
    QString text = QLocale::c().toString(m_value, 'f', decimals);
    if (decimals && text.endsWith(QLatin1String(".0")))
        text.chop(2);
    kit::drawLabel(p, number(), text + m_suffix, isEnabled() ? c.text : c.textDim,
        Qt::AlignHCenter | Qt::AlignVCenter);
}

void ThinSlider::change(double value)
{
    value = std::clamp(value, m_min, m_max);
    const double steps = std::pow(10.0, value < 10 ? m_decimals : 0);
    value = std::clamp(std::round(value * steps) / steps, m_min, m_max);
    if (value == m_value)
        return;
    m_value = value;
    update();
    emit valueChanged(value);
}

void ThinSlider::setFromX(double x)
{
    const QRectF g = groove();
    const double t = std::clamp((x - g.left()) / std::max(1.0, g.width()), 0.0, 1.0);
    change(m_min + (m_max - m_min) * std::pow(t, m_gamma));
}

void ThinSlider::mousePressEvent(QMouseEvent *event)
{
    if (event->button() != Qt::LeftButton)
        return;
    if (number().contains(event->position().toPoint()) || groove().width() < kit::px(20)) {
        edit();
        return;
    }
    m_drag = true;
    setFromX(event->position().x());
}

void ThinSlider::mouseMoveEvent(QMouseEvent *event)
{
    if (m_drag)
        setFromX(event->position().x());
}

void ThinSlider::mouseReleaseEvent(QMouseEvent *)
{
    m_drag = false;
}

void ThinSlider::wheelEvent(QWheelEvent *event)
{
    const double t = std::pow((m_value - m_min) / (m_max - m_min), 1.0 / m_gamma)
        + event->angleDelta().y() / 120.0 * 0.02;
    double v = m_min + (m_max - m_min) * std::pow(std::clamp(t, 0.0, 1.0), m_gamma);
    // A notch always does something, also for small sizes.
    const double step = m_value < 10 && m_decimals ? 0.1 : 1;
    if (std::abs(v - m_value) < step)
        v = m_value + (event->angleDelta().y() > 0 ? step : -step);
    change(v);
    event->accept();
}

void ThinSlider::edit()
{
    kit::InlineEdit::open(this, number().adjusted(0, 3, 0, -3), QLocale::c().toString(m_value, 'g', 5),
        [this](const QString &text) {
            bool ok = false;
            const double v = kit::parseNumber(text, &ok, m_suffix);
            if (ok)
                change(v);
        });
}

// ---- QuickBar ------------------------------------------------------------------------

QuickBar::QuickBar(Document *doc, ToolManager *tools, CanvasView *canvas, QWidget *parent)
    : QWidget(parent)
    , m_doc(doc)
    , m_tools(tools)
    , m_canvas(canvas)
    , m_layout(new QHBoxLayout(this))
{
    setObjectName(QStringLiteral("quickBar"));
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    m_layout->setContentsMargins(6, 2, 6, 2);
    m_layout->setSpacing(kit::px(2));
    m_layout->addStretch(1);

    m_undo = addButton(QStringLiteral("actions/undo"), tr("Undo"));
    m_redo = addButton(QStringLiteral("actions/redo"), tr("Redo"));
    m_undo->setProperty("wpCommand", QStringLiteral("edit.undo"));
    m_redo->setProperty("wpCommand", QStringLiteral("edit.redo"));
    connect(m_undo, &QToolButton::clicked, doc, [doc] { doc->undoStack()->undo(); });
    connect(m_redo, &QToolButton::clicked, doc, [doc] { doc->undoStack()->redo(); });
    auto undoState = [this, doc]() {
        const QUndoStack *stack = doc->undoStack();
        m_undo->setEnabled(stack->canUndo());
        m_redo->setEnabled(stack->canRedo());
        m_undo->setToolTip(stack->canUndo() ? tr("Undo %1").arg(stack->undoText()) : tr("Undo"));
        m_redo->setToolTip(stack->canRedo() ? tr("Redo %1").arg(stack->redoText()) : tr("Redo"));
    };
    connect(doc, &Document::undoStateChanged, this, undoState);
    undoState();
    addGap();

    m_size = new ThinSlider(QStringLiteral("shell/size"), tr("Brush size"), this);
    m_size->setSuffix(QStringLiteral("px"));
    m_size->setDecimals(1);
    m_opacity = new ThinSlider(QStringLiteral("shell/opacity"), tr("Opacity"), this);
    m_opacity->setSuffix(QStringLiteral("%"));
    m_opacity->setRange(1, 100);
    m_size->setObjectName(QStringLiteral("brushSize"));
    m_opacity->setObjectName(QStringLiteral("brushOpacity"));
    m_layout->addWidget(m_size);
    m_layout->addWidget(m_opacity);
    connect(m_size, &ThinSlider::valueChanged, this, [this](double v) {
        if (m_tool)
            m_tool->setBrushSize(v);
    });
    connect(m_opacity, &ThinSlider::valueChanged, this, [this](double v) {
        if (m_tool)
            m_tool->setBrushOpacity(v / 100.0);
    });
    addGap();

    auto *fit = addButton(QStringLiteral("actions/fit"), tr("Fit the Stage in the View"));
    connect(fit, &QToolButton::clicked, canvas, &CanvasView::resetView);
    auto *upright = addButton(QStringLiteral("cspui/reset-rotation"), tr("Turn the View Upright"));
    connect(upright, &QToolButton::clicked, canvas, &CanvasView::resetRotation);
    m_mirror = addButton(QStringLiteral("actions/mirror"), tr("Mirror the View"));
    m_mirror->setCheckable(true);
    kit::setTipPicture(m_mirror, QStringLiteral("mirror"));
    connect(m_mirror, &QToolButton::clicked, canvas, &CanvasView::setMirrored);
    auto viewState = [this, upright]() {
        upright->setEnabled(std::abs(m_canvas->rotation()) > 0.01);
        m_mirror->setChecked(m_canvas->isMirrored());
    };
    connect(canvas, &CanvasView::viewChanged, this, viewState);
    viewState();
    addGap();
    m_layout->addStretch(1);

    connect(tools, &ToolManager::currentToolChanged, this, &QuickBar::followTool);
    followTool(tools->currentTool());
}

kit::IconButton *QuickBar::addButton(const QString &iconName, const QString &tip)
{
    auto *b = new kit::IconButton(iconName, tip, this);
    b->setObjectName(iconName);
    // Before the stretch at the end.
    const int last = m_layout->count();
    const bool ends = last > 1 && m_layout->itemAt(last - 1)->spacerItem();
    m_layout->insertWidget(ends ? last - 1 : last, b);
    return b;
}

void QuickBar::addAction(QAction *action, const QString &id)
{
    auto *b = addButton(QString(), QString());
    b->setDefaultAction(action);
    b->setObjectName(id.isEmpty() ? QStringLiteral("action:") + action->text().remove(QLatin1Char('&')) : id);
}

void QuickBar::finishSetup()
{
    m_customiser = new BarCustomiser(QStringLiteral("quickBar"), this, m_layout, m_tools);
    int separators = 0;
    for (int i = 0; i < m_layout->count(); ++i) {
        QWidget *w = m_layout->itemAt(i)->widget();
        if (!w)
            continue;
        if (w->objectName() == QLatin1String("barSeparator"))
            m_customiser->addItem(QStringLiteral("sep:%1").arg(++separators), w);
        else
            m_customiser->addItem(w->objectName(), w);
    }
    m_customiser->load();
}

QWidget *QuickBar::separator()
{
    auto *line = new QFrame(this);
    line->setObjectName(QStringLiteral("barSeparator"));
    // A thin line with room beside it.
    line->setFixedSize(11, kit::px(18));
    return line;
}

void QuickBar::addGap()
{
    const int last = m_layout->count();
    const bool ends = last > 1 && m_layout->itemAt(last - 1)->spacerItem();
    int at = ends ? last - 1 : last;
    m_layout->insertWidget(at, separator());
}

void QuickBar::followTool(Tool *tool)
{
    if (m_tool)
        disconnect(m_tool, &Tool::optionsChanged, this, &QuickBar::refresh);
    m_tool = tool;
    if (tool)
        connect(tool, &Tool::optionsChanged, this, &QuickBar::refresh);
    refresh();
}

void QuickBar::refresh()
{
    const bool size = m_tool && m_tool->hasBrushSize();
    const bool opacity = m_tool && m_tool->hasBrushOpacity();
    m_size->setEnabled(size);
    m_opacity->setEnabled(opacity);
    if (size) {
        m_size->setRange(0.5, m_tool->brushSizeMaximum(), 3.0);
        m_size->setValue(m_tool->brushSize());
    }
    m_opacity->setValue(opacity ? m_tool->brushOpacity() * 100.0 : 100.0);
}

QSize QuickBar::sizeHint() const
{
    return QSize(m_layout->sizeHint().width(), kit::px(36));
}

QSize QuickBar::minimumSizeHint() const
{
    return QSize(0, kit::px(36)); // Clips instead of making the canvas column wide
}

void QuickBar::resizeEvent(QResizeEvent *event)
{
    // The sliders give room as the bar gets narrow, so that no button is lost.
    for (int level = width() < kit::px(860) ? 1 : 0; level <= 2; ++level) {
        m_size->setCompact(level);
        m_opacity->setCompact(level);
        m_layout->invalidate();
        if (m_layout->sizeHint().width() <= width())
            break;
    }
    QWidget::resizeEvent(event);
}

void QuickBar::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.fillRect(rect(), Theme::colors().window);
}

} // namespace wp
