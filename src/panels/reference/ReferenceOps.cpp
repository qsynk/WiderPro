#include "panels/reference/ReferenceOps.h"

#include "core/Document.h"

#include <QCoreApplication>

namespace wp::reference {

ColorId pickColor(Document *doc, const QColor &color)
{
    if (!doc || !color.isValid())
        return 0;
    QColor c = color;
    c.setAlpha(255);
    const ColorId id = doc->scene().palettes.idFor(c);
    doc->setCurrentColor(id);
    return id;
}

} // namespace wp::reference
