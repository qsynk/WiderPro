#pragma once

// What the side buttons of a pen and its eraser end do.

#include <QString>
#include <QStringList>

namespace wp::penbuttons {

enum class Action { RightClick, Pan, PickColour, Undo, Eraser, Nothing };

enum class Part {
    Lower, // Usually reported as the right button
    Upper, // ... as the middle button
    EraserEnd,
};

Action action(Part part);
void setAction(Part part, Action action);
// The choices offered for a part, and their names, in the same order.
QList<Action> choices(Part part);
QStringList choiceNames(Part part);

} // namespace wp::penbuttons
