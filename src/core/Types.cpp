#include "core/Types.h"

#include <QCoreApplication>
#include <QRandomGenerator>

namespace wp {

Uid newUid()
{
    Uid id = 0;
    while (id == 0)
        id = QRandomGenerator::global()->generate64();
    return id;
}

QString artLayerName(ArtLayer layer)
{
    switch (layer) {
    case ArtLayer::Underlay:
        return QCoreApplication::translate("wp", "Underlay");
    case ArtLayer::Colour:
        return QCoreApplication::translate("wp", "Colour Art");
    case ArtLayer::Line:
        return QCoreApplication::translate("wp", "Line Art");
    case ArtLayer::Overlay:
        return QCoreApplication::translate("wp", "Overlay");
    }
    return {};
}

QString artLayerShortName(ArtLayer layer)
{
    switch (layer) {
    case ArtLayer::Underlay:
        return QStringLiteral("U");
    case ArtLayer::Colour:
        return QStringLiteral("C");
    case ArtLayer::Line:
        return QStringLiteral("L");
    case ArtLayer::Overlay:
        return QStringLiteral("O");
    }
    return {};
}

} // namespace wp
