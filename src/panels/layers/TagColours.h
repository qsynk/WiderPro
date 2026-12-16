#pragma once

#include <QColor>
#include <QCoreApplication>
#include <QList>

namespace wp {

// The single table of layer colour tags, shared by the Layers panel context
// menu and the Layer Properties combo so a tag set in one reads back in the other.
struct TagColour {
    const char *name; // translated in the "wp::LayerTags" context
    QColor colour;
};

inline const QList<TagColour> &layerTagColours()
{
    static const QList<TagColour> colours = {
        { QT_TRANSLATE_NOOP("wp::LayerTags", "Red"), QColor(224, 93, 93) },
        { QT_TRANSLATE_NOOP("wp::LayerTags", "Orange"), QColor(232, 145, 58) },
        { QT_TRANSLATE_NOOP("wp::LayerTags", "Yellow"), QColor(224, 192, 64) },
        { QT_TRANSLATE_NOOP("wp::LayerTags", "Green"), QColor(95, 184, 106) },
        { QT_TRANSLATE_NOOP("wp::LayerTags", "Cyan"), QColor(63, 182, 176) },
        { QT_TRANSLATE_NOOP("wp::LayerTags", "Blue"), QColor(76, 143, 224) },
        { QT_TRANSLATE_NOOP("wp::LayerTags", "Purple"), QColor(155, 111, 224) },
        { QT_TRANSLATE_NOOP("wp::LayerTags", "Pink"), QColor(224, 111, 174) },
    };
    return colours;
}

} // namespace wp
