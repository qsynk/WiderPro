#include "tools/symbols/SymbolBar.h"

#include "core/Document.h"
#include "tools/symbols/SymbolEditing.h"
#include "widgets/kit/Kit.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QToolButton>

namespace wp {

SymbolBar::SymbolBar(Document &doc, QWidget *parent)
    : QWidget(parent)
    , m_doc(doc)
{
    m_row = new QHBoxLayout(this);
    m_row->setContentsMargins(kit::px(4), kit::px(2), kit::px(8), kit::px(2));
    m_row->setSpacing(kit::px(2));
    connect(&SymbolEditing::of(doc), &SymbolEditing::changed, this, &SymbolBar::rebuild);
    move(kit::px(10), kit::px(10));
    hide();
    rebuild();
}

void SymbolBar::rebuild()
{
    const QVector<SymbolEditing::Step> steps = SymbolEditing::of(m_doc).path();
    QStringList names;
    if (!steps.isEmpty()) {
        names << steps.first().from;
        for (const SymbolEditing::Step &step : steps)
            names << step.into;
        names.last() = m_doc.scene().timelineName; // It may have been renamed
    }
    if (names == m_crumbs)
        return;
    m_crumbs = names;
    while (QLayoutItem *item = m_row->takeAt(0)) {
        if (QWidget *w = item->widget()) {
            w->hide();
            w->deleteLater(); // Maybe from its own click
        }
        delete item;
    }
    for (int i = 0; i < names.size(); ++i) {
        if (i) {
            auto *between = new QLabel(QStringLiteral("\u203a"), this);
            between->setProperty("dim", true);
            m_row->addWidget(between);
        }
        auto *crumb = new QToolButton(this);
        crumb->setAutoRaise(true);
        crumb->setText(names[i]);
        crumb->setFocusPolicy(Qt::NoFocus);
        const int up = int(names.size()) - 1 - i;
        if (up > 0) {
            crumb->setToolTip(tr("Back to %1").arg(names[i]));
            connect(crumb, &QToolButton::clicked, this,
                [this, up] { SymbolEditing::of(m_doc).leave(up); });
        } else {
            QFont bold = crumb->font();
            bold.setBold(true);
            crumb->setFont(bold);
        }
        m_row->addWidget(crumb);
    }
    setVisible(!names.isEmpty());
    adjustSize();
    raise();
}

void SymbolBar::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(Qt::NoPen);
    p.setBrush(kit::card());
    p.drawRoundedRect(QRectF(rect()), kit::px(8), kit::px(8));
}

} // namespace wp
