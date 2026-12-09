#include "app/shell/RailWidgets.h"

#include "app/Theme.h"
#include "core/Document.h"

#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>

namespace wp {

FlyoutToolButton::FlyoutToolButton(QWidget *parent)
    : QToolButton(parent)
{
}

void FlyoutToolButton::setHasFlyout(bool on)
{
    if (m_flyout == on)
        return;
    m_flyout = on;
    update();
}

void FlyoutToolButton::paintEvent(QPaintEvent *event)
{
    QToolButton::paintEvent(event);
    if (!m_flyout)
        return;
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const ThemeColors &c = Theme::colors();
    QColor col = isChecked() ? c.accent : c.textDim;
    p.setPen(Qt::NoPen);
    p.setBrush(col);
    const double r = width() - 4.5;
    const double b = height() - 4.5;
    QPainterPath tri;
    tri.moveTo(r, b - 5);
    tri.lineTo(r, b);
    tri.lineTo(r - 5, b);
    tri.closeSubpath();
    p.drawPath(tri);
}

// ---------------------------------------------------------------------------

ColourChips::ColourChips(Document *doc, QWidget *parent)
    : QWidget(parent)
    , m_doc(doc)
    , m_last(doc->currentColor())
{
    setObjectName(QStringLiteral("colourChips"));
    setCursor(Qt::PointingHandCursor);
    setFixedSize(36, 40);
    setToolTip(tr("Foreground colour: click to open the Colour panel\n"
                  "Background: the previous colour. Press X to swap."));
    connect(doc, &Document::currentColorChanged, this, [this](ColorId id) { onColourChanged(id); });
    connect(doc, &Document::paletteChanged, this, qOverload<>(&QWidget::update));
    connect(doc, &Document::documentReset, this, [this]() {
        m_background = 0;
        m_last = m_doc->currentColor();
        update();
    });
}

void ColourChips::onColourChanged(ColorId id)
{
    if (!m_swapping && id != m_last) {
        // The colour that was current becomes the background chip.
        if (m_last != 0 && m_doc->scene().palettes.resolve(m_last))
            m_background = m_last;
    }
    m_last = id;
    update();
}

QColor ColourChips::foregroundColour() const
{
    return m_doc->scene().palettes.colorOf(m_doc->currentColor());
}

QColor ColourChips::backgroundColour() const
{
    if (m_background != 0 && m_doc->scene().palettes.resolve(m_background))
        return m_doc->scene().palettes.colorOf(m_background);
    return m_doc->scene().backgroundColor;
}

bool ColourChips::swap()
{
    if (m_background == 0 || !m_doc->scene().palettes.resolve(m_background))
        return false;
    const ColorId fg = m_doc->currentColor();
    const ColorId bg = m_background;
    m_swapping = true;
    m_background = fg;
    m_doc->setCurrentColor(bg);
    m_swapping = false;
    m_last = bg;
    update();
    return true;
}

void ColourChips::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const ThemeColors &c = Theme::colors();
    const QRectF bgRect(14, 16, 18, 18);
    const QRectF fgRect(4, 4, 20, 20);
    p.setPen(QPen(c.border, 1));
    p.setBrush(backgroundColour());
    p.drawRoundedRect(bgRect, 4, 4);
    // Fine outline keeps both chips readable on any colour.
    p.setPen(QPen(c.window, 2));
    p.setBrush(foregroundColour());
    p.drawRoundedRect(fgRect.adjusted(-1, -1, 1, 1), 5, 5);
    p.setPen(QPen(c.textDim, 1));
    p.setBrush(Qt::NoBrush);
    p.drawRoundedRect(fgRect, 4, 4);
}

void ColourChips::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton && rect().contains(event->position().toPoint()))
        emit clicked();
}

} // namespace wp
