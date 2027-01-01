#include "tools/lettering/TextBox.h"

#include "app/Theme.h"
#include "widgets/kit/Kit.h"

#include <QKeyEvent>
#include <QTextBlock>

#include <algorithm>

namespace wp {

TextBox::TextBox(QWidget *canvas)
    : QPlainTextEdit(canvas)
{
    const ThemeColors &t = Theme::colors();
    setFrameShape(QFrame::NoFrame);
    setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setPlaceholderText(tr("Type, then Ctrl+Enter"));
    document()->setDocumentMargin(kit::px(5));
    setStyleSheet(QStringLiteral("QPlainTextEdit { background: %1; color: %2; border: 1px solid %3; }")
            .arg(kit::card().name(), t.text.name(), t.accent.name()));
    connect(this, &QPlainTextEdit::textChanged, this, [this]() { place(m_area); });
}

void TextBox::place(const QRectF &area)
{
    m_area = area;
    const QWidget *canvas = parentWidget();
    if (!canvas)
        return;
    int lines = 0;
    for (QTextBlock block = document()->begin(); block.isValid(); block = block.next())
        lines += std::max(1, block.lineCount());
    const int w = std::min(canvas->width(), std::max(kit::px(260), std::min(kit::px(440), int(area.width()))));
    const int h = std::min(canvas->height(),
        std::clamp(lines, 1, 6) * fontMetrics().lineSpacing() + kit::px(12));
    const int gap = kit::px(16);
    int y = int(area.bottom()) + gap;
    if (y + h > canvas->height())
        y = int(area.top()) - gap - h;
    setGeometry(std::clamp(int(area.center().x()) - w / 2, 0, std::max(0, canvas->width() - w)),
        std::clamp(y, 0, std::max(0, canvas->height() - h)), w, h);
    ensureCursorVisible();
}

bool TextBox::event(QEvent *event)
{
    if (event->type() == QEvent::ShortcutOverride || event->type() == QEvent::KeyPress) {
        const auto *key = static_cast<QKeyEvent *>(event);
        const bool finish = (key->modifiers() & Qt::ControlModifier)
            && (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter);
        const bool drop = key->key() == Qt::Key_Escape;
        if (finish || drop) {
            if (event->type() == QEvent::KeyPress)
                emit done(finish);
            event->accept();
            return true;
        }
    }
    return QPlainTextEdit::event(event);
}

} // namespace wp
