#pragma once

// Shortcut presets (roadmap G160): WiderPro (the defaults), Clip Studio Paint,
// Paint Tool SAI, Toon Boom Harmony, TVPaint and Photoshop. Each preset is a
// JSON map from command / tool ids ("tool.brush", "edit.undo") to portable key
// sequences, shipped as a resource (resources/shortcuts/<id>.json).

#include <QMap>
#include <QString>
#include <QStringList>
#include <QVector>

namespace wp {

class ActionManager;

struct ShortcutPresetInfo {
    QString id; // "csp"
    QString name; // "Clip Studio Paint"
};

struct ShortcutPresetReport {
    bool ok = false;
    int applied = 0; // Shortcuts set by the preset
    QStringList missing; // Preset ids with no action (not registered in this build)
    // Commands that lost their shortcut because the preset gave it to another
    // command: "id|key|winnerId".
    QStringList conflicts;
};

class ShortcutPresets {
public:
    static QVector<ShortcutPresetInfo> all();
    static QString resourcePath(const QString &presetId);
    // The id -> key map of a preset (empty for "widerpro", which is the
    // defaults). `ok` tells whether the preset exists and parses.
    static QMap<QString, QString> load(const QString &presetId, bool *ok = nullptr);
    // Resets every shortcut to its default and applies the preset in one step.
    // Where the preset gives a key that another command (outside the preset)
    // holds, the preset wins and the other command is left without it; these
    // are listed in the report. The result stays customisable.
    static ShortcutPresetReport apply(const QString &presetId, ActionManager *am);
    // Id of the last applied preset ("" = none/customised), from Preferences.
    static QString current();
};

} // namespace wp
