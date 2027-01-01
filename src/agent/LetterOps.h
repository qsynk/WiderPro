#pragma once

#include "agent/Wpl.h"

#include <QColor>

namespace wp::agent {

bool isLetterOperation(const QString &verb); // txt, bal, say
// One of them, on the current layer and frame. `ink`: the script's `col`, if it
// has one. The letters of what was made go into `made`.
Reply letterOperation(const AppContext &ctx, const QString &line, double grid, const QColor &ink,
    QVector<Uid> *made);
// wp_get texts [PAGE|all] [@offset]
Reply listTexts(Document &doc, const QStringList &words);
// For `obj ID` and `objs`: what a balloon or a text is made from, instead of
// its outlines. Empty for anything else.
QString describeText(const Document &doc, const ArtContent &art, Uid fill, const QTransform &toGrid, bool brief);

} // namespace wp::agent
