#pragma once
#include "core/SoundTrack.h"
#include "core/Types.h"

#include <QStringList>

namespace wp {
class Document;
struct MouthPlan {
    int first = 0;
    QVector<int> shapes;
    QVector<int> levels;
};
MouthPlan analyseMouth(SoundTrack track, double fps, int frames);
bool applyMouth(Document &doc, Uid layer, const MouthPlan &plan, const QStringList &drawings,
    const QString &speaker);
} // namespace wp
