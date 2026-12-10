#include "widgets/ClipBox.h"

#include <QEvent>

#include <algorithm>

namespace wp {

ClipBox::ClipBox(QWidget *content, QWidget *parent)
    : QWidget(parent)
    , m_content(content)
{
    content->setParent(this);
    content->installEventFilter(this);
    setSizePolicy(QSizePolicy::Ignored, content->sizePolicy().verticalPolicy());
    place();
}

QSize ClipBox::sizeHint() const
{
    return m_content->sizeHint();
}

QSize ClipBox::minimumSizeHint() const
{
    return QSize(0, m_content->minimumSizeHint().height());
}

void ClipBox::resizeEvent(QResizeEvent *)
{
    place();
}

bool ClipBox::eventFilter(QObject *watched, QEvent *event)
{
    // The content's preferred size changed (widgets added, text changed).
    if (watched == m_content && event->type() == QEvent::LayoutRequest) {
        updateGeometry();
        place();
    }
    return QWidget::eventFilter(watched, event);
}

void ClipBox::place()
{
    const int w = std::max(width(), m_content->sizeHint().width());
    m_content->setGeometry(0, 0, w, height());
}

} // namespace wp
