#include "core/Timesheet.h"

#include <cmath>

namespace wp {

const DialogueEntry *Timesheet::dialogueAt(int frame) const
{
    for (const DialogueEntry &d : dialogue)
        if (frame >= d.start && frame <= d.end)
            return &d;
    return nullptr;
}

QString secondsPlusFrames(int frames, double fps)
{
    const int perSecond = std::max(1, int(std::lround(fps)));
    return QStringLiteral("%1+%2").arg(frames / perSecond).arg(frames % perSecond);
}

} // namespace wp
