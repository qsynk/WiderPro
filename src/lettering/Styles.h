#pragma once

#include "core/Palette.h"
#include "lettering/Balloon.h"

#include <QString>
#include <QVector>

namespace wp::lettering {

// A named way balloons look: everything but their place, words and tails.
struct NamedStyle {
    QString name;
    QString id; // "speech" ... for the ones that come along, else the name
    Balloon look;
    bool builtIn = false;
};

// speech, thought, shout, whisper, narration, sfx, then the user's.
QVector<NamedStyle> styles();
const Balloon &plainLook(); // The speech style
// Keeps `look` under `name` with the preferences; palette colours become plain ones.
void saveStyle(const QString &name, const Balloon &look, const PaletteList &palettes);
void removeStyle(const QString &name);
// `look` given to a balloon: words, place, size and tails stay its own.
Balloon styled(const Balloon &balloon, const Balloon &look);
// The tail a new balloon of this shape and size starts with (none for boxes).
QVector<Tail> startTails(Shape shape, const QSizeF &size, double width = 0);

} // namespace wp::lettering
