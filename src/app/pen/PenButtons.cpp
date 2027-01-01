#include "app/pen/PenButtons.h"

#include "app/Preferences.h"

#include <QCoreApplication>

#include <array>

namespace wp::penbuttons {

namespace {
    struct Info {
        const char *key;
        Action standard;
    };
    Info info(Part part)
    {
        switch (part) {
        case Part::Lower: return { "pen/lowerButton", Action::RightClick };
        case Part::Upper: return { "pen/upperButton", Action::Pan };
        case Part::EraserEnd: break;
        }
        return { "pen/eraserEnd", Action::Eraser };
    }
    // Stored by name, so that the list can change.
    constexpr std::array<const char *, 6> kNames { "right-click", "pan", "pick-colour", "undo", "eraser", "nothing" };
} // namespace

QList<Action> choices(Part part)
{
    if (part == Part::EraserEnd)
        return { Action::Eraser, Action::PickColour, Action::Pan, Action::Undo, Action::Nothing };
    return { Action::RightClick, Action::Pan, Action::PickColour, Action::Undo, Action::Eraser, Action::Nothing };
}

QStringList choiceNames(Part part)
{
    QStringList out;
    for (const Action a : choices(part)) {
        const char *name = a == Action::RightClick ? QT_TRANSLATE_NOOP("wp::PenButtons", "Right click")
            : a == Action::Pan                     ? QT_TRANSLATE_NOOP("wp::PenButtons", "Move the page")
            : a == Action::PickColour              ? QT_TRANSLATE_NOOP("wp::PenButtons", "Pick colour")
            : a == Action::Undo                    ? QT_TRANSLATE_NOOP("wp::PenButtons", "Undo")
            : a == Action::Eraser                  ? QT_TRANSLATE_NOOP("wp::PenButtons", "Erase")
                                                   : QT_TRANSLATE_NOOP("wp::PenButtons", "Nothing");
        out << QCoreApplication::translate("wp::PenButtons", name);
    }
    return out;
}

Action action(Part part)
{
    const Info i = info(part);
    const QString stored = Preferences::instance()->value(QString::fromLatin1(i.key)).toString();
    for (const Action a : choices(part))
        if (stored == QLatin1String(kNames[size_t(a)]))
            return a;
    return i.standard;
}

void setAction(Part part, Action a)
{
    Preferences::instance()->setValue(QString::fromLatin1(info(part).key), QString::fromLatin1(kNames[size_t(a)]));
}

} // namespace wp::penbuttons
