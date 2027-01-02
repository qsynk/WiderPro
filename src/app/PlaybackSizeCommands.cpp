// Playing at half size when frames cannot be made fast enough (G190).

#include "app/CommandRegistry.h"
#include "app/Preferences.h"

namespace wp {

WP_REGISTER_COMMAND({ "anim.halfWhenSlow", QT_TRANSLATE_NOOP("wp::Commands", "Half Size When Playback Is Slow"),
    "Animation", 305, {},
    [](const AppContext &) {
        Preferences *prefs = Preferences::instance();
        const QString key = QStringLiteral("playback/halfWhenSlow");
        prefs->setValue(key, !prefs->value(key, true).toBool());
    },
    {},
    [](const AppContext &) { return Preferences::instance()->value("playback/halfWhenSlow", true).toBool(); } })

} // namespace wp
