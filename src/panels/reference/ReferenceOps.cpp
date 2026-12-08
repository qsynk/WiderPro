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
    ColorId id = doc->scene().palettes.findColor(c);
    if (!id) {
        const QString name = QCoreApplication::translate("wp::reference", "Ref %1")
                                 .arg(c.name(QColor::HexRgb));
        doc->modifyPalettes(QCoreApplication::translate("wp::reference", "Add Reference Colour"),
            [&](PaletteList &list) {
                if (list.palettes.isEmpty()) {
                    Palette p;
                    p.uid = newUid();
                    p.name = QCoreApplication::translate("wp::reference", "Palette");
                    list.palettes.push_back(p);
                }
                id = list.palettes.first().addSolid(name, c);
            });
    }
    if (id)
        doc->setCurrentColor(id);
    return id;
}

} // namespace wp::reference
