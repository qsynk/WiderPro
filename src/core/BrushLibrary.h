#pragma once

#include "core/BrushPreset.h"

#include <QHash>
#include <QObject>
#include <QStringList>
#include <QVector>

#include <memory>

namespace wp {

// A group of presets shown together (a "sub-tool group": Pen, Pencil...).
struct BrushGroup {
    QString id; // brushgroup ids, or any user group
    QString name; // Translated
    QString icon; // wp::icon() name
};

// All brush presets: the built-in set plus the user's own, which live as
// .wpbrush files in the user's brush folder. A changed built-in preset is
// stored there under the same id and can be reset. Tools remember which
// preset they use (per tool id).
class BrushLibrary : public QObject {
    Q_OBJECT

public:
    static BrushLibrary *instance();

    // For tests and portable setups: where user presets are read and written.
    // Defaults to <AppData>/brushes. Reloads the user presets.
    void setUserFolder(const QString &folder);
    QString userFolder() const { return m_userFolder; }

    QVector<BrushGroup> groups() const; // Built-in groups first, in UI order
    QVector<const BrushPreset *> presets(const QString &group) const; // In display order
    QVector<const BrushPreset *> allPresets() const;
    const BrushPreset *preset(const QString &id) const;
    // The built-in definition of `id` (even if the user changed it), or null.
    const BrushPreset *builtinPreset(const QString &id) const;
    bool isModifiedBuiltin(const QString &id) const;

    // Adds a user preset (a new id is made if empty or taken); returns the id.
    QString addPreset(BrushPreset preset);
    // Adds many with one presetsChanged. `unsaved` counts the files that could not
    // be written; lastSaveError() then holds the last reason.
    QStringList addPresets(const QVector<BrushPreset> &presets, int *unsaved = nullptr);
    // Replaces the preset with preset.id (built-ins become modified built-ins).
    bool updatePreset(const BrushPreset &preset);
    // Why the last write of a preset file failed (empty if it succeeded); the in-memory
    // change is kept either way.
    QString lastSaveError() const { return m_lastSaveError; }
    bool removePreset(const QString &id); // User presets only
    bool resetPreset(const QString &id); // Built-in presets: back to the defaults
    bool movePreset(const QString &id, int newIndex); // Within its group

    // Groups of the user's own. Their names and the order of all groups are
    // kept in groups.json beside the brushes.
    QString addGroup(const QString &name); // Returns its id; empty for no name
    bool isUserGroup(const QString &id) const;
    bool renameGroup(const QString &id, const QString &name); // User groups only
    // User groups only; their brushes move to Decoration, none is deleted.
    bool removeGroup(const QString &id);
    bool moveGroup(const QString &id, int newIndex);

    // .wpbrush files; importFile also takes images (a tip from a grayscale
    // or alpha image) and, where supported, other apps' brush files. Returns
    // the ids of the imported presets.
    bool exportPreset(const QString &id, const QString &path, QString *error = nullptr) const;
    QStringList importFile(const QString &path, QString *error = nullptr);
    static QStringList importFilters(); // For file dialogs
    // What the last import left out or could only approximate.
    QStringList lastImportNotes() const { return m_lastImportNotes; }
    // Several brushes in one file to share (.wpbrushset).
    bool exportSet(const QStringList &ids, const QString &path, const QString &name,
        QString *error = nullptr) const;

    // The preset a tool uses (falls back to the first preset of `fallbackGroup`).
    QString currentPresetId(const QString &toolId, const QString &fallbackGroup) const;
    void setCurrentPresetId(const QString &toolId, const QString &presetId);

signals:
    void presetsChanged(); // Added, removed, reordered, reset
    void presetChanged(const QString &id); // Settings of one preset changed
    void currentPresetChanged(const QString &toolId, const QString &presetId);

private:
    BrushLibrary();
    void loadBuiltins();
    void loadUserPresets();
    QString addPresetQuiet(BrushPreset preset); // addPreset without the signal
    bool saveUserPreset(const BrushPreset &preset, QString *error = nullptr) const;
    void loadGroups();
    void saveGroups() const;

    QVector<BrushGroup> m_groups;
    QVector<std::shared_ptr<BrushPreset>> m_builtins; // Pristine definitions
    QVector<std::shared_ptr<BrushPreset>> m_presets; // What the user sees (display order)
    QHash<QString, QString> m_current; // tool id -> preset id
    QString m_userFolder;
    QString m_lastSaveError;
    QStringList m_lastImportNotes;
};

// The built-in presets (core/BuiltinBrushes.cpp): tips and textures
// are generated procedurally, so no image files ship with the app.
QVector<BrushPreset> builtinBrushPresets();
QVector<BrushGroup> builtinBrushGroups();
// Further ones (core/NatureBrushes.cpp): plants, sky, weather, tones.
QVector<BrushPreset> natureBrushPresets();
QVector<BrushGroup> natureBrushGroups();

} // namespace wp
