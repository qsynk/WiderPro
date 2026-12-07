#include "tools/Tool.h"

#include "tools/ToolManager.h"

#include <QCoreApplication>

namespace wp {

QString Tool::categoryName(Category c)
{
    switch (c) {
    case Category::Selection:
        return QCoreApplication::translate("wp::Tool", "Selection");
    case Category::Drawing:
        return QCoreApplication::translate("wp::Tool", "Drawing");
    case Category::InkPaint:
        return QCoreApplication::translate("wp::Tool", "Ink & Paint");
    case Category::Shapes:
        return QCoreApplication::translate("wp::Tool", "Shapes");
    case Category::Utilities:
        return QCoreApplication::translate("wp::Tool", "Utilities");
    case Category::Navigation:
        return QCoreApplication::translate("wp::Tool", "Navigation");
    case Category::Animation:
        return QCoreApplication::translate("wp::Tool", "Animation");
    case Category::Paperless:
        return QCoreApplication::translate("wp::Tool", "Paperless");
    }
    return {};
}

Tool::Tool(QObject *parent)
    : QObject(parent)
{
}

QString Tool::iconName() const
{
    return QStringLiteral("tools/") + id();
}

void Tool::setContext(Document *doc, CanvasView *canvas, ToolManager *manager)
{
    m_doc = doc;
    m_canvas = canvas;
    m_manager = manager;
}

void Tool::showMessage(const QString &message, int timeoutMs)
{
    if (m_manager)
        emit m_manager->message(message, timeoutMs);
}

} // namespace wp
