#include "app/shell/RailWidgets.h"

#include "app/Theme.h"
#include "core/Document.h"
#include "widgets/kit/Kit.h"

#include <QMouseEvent>
#include <QPainter>

namespace wp {

ColourChips::ColourChips(Document *doc, QWidget *parent)
    : QWidget(parent)
    , m_doc(doc)
{
    setObjectName(QStringLiteral("colourChips"));
    setCursor(Qt::PointingHandCursor);
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    setToolTip(tr("Colour. The one behind is kept ready: click it, or press X, to swap."));
    for (auto signal : { &Document::currentColorChanged, &Document::secondaryColorChanged })
        connect(doc, signal, this, [this](ColorId) { update(); });
    connect(doc, &Document::paletteChanged, this, qOverload<>(&QWidget::update));
    connect(doc, &Document::documentReset, this, qOverload<>(&QWidget::update));
}

QSize ColourChips::sizeHint() const
{
    return QSize(kit::px(34), kit::px(36));
}

QRectF ColourChips::front() const
{
    return QRectF(kit::px(3), kit::px(3), kit::px(20), kit::px(20));
}

QRectF ColourChips::back() const
{
    return front().translated(kit::px(10), kit::px(11));
}

void ColourChips::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const ThemeColors &c = Theme::colors();
    const double r = kit::px(5);
    auto chip = [&](const QRectF &where, ColorId id) {
        // A gap and a fine line keep any colour apart from the other and the strip.
        p.setPen(Qt::NoPen);
        p.setBrush(c.window);
        p.drawRoundedRect(where.adjusted(-2, -2, 2, 2), r + 2, r + 2);
        p.setPen(QPen(c.textDim, 1));
        p.setBrush(m_doc->scene().palettes.colorOf(id));
        p.drawRoundedRect(where, r, r);
    };
    chip(back(), m_doc->secondaryColor());
    chip(front(), m_doc->currentColor());
}

void ColourChips::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() != Qt::LeftButton || !rect().contains(event->position().toPoint()))
        return;
    if (back().contains(event->position()) && !front().contains(event->position()))
        m_doc->swapColors();
    else
        emit clicked();
}

} // namespace wp
