#pragma once

#include <QString>
#include <QStringList>
#include <QVariantMap>
#include <QVector>
#include <QWidget>

#include <functional>

class QComboBox;
class QToolButton;

namespace wp {

// Compact "named presets" row: a combo of presets plus save / rename / delete
// buttons. User presets live in QSettings under "presets/<toolId>/<name>" as a
// QVariantMap of the tool settings; built-in presets are read-only.
class PresetBar : public QWidget {
    Q_OBJECT

public:
    struct Preset {
        QString name;
        QVariantMap values;
    };

    // `current` returns the tool's present settings (used by "save").
    PresetBar(const QString &toolId, std::function<QVariantMap()> current,
        const QVector<Preset> &builtins, QWidget *parent = nullptr);

    QString toolId() const { return m_toolId; }
    QStringList presetNames() const; // Built-ins first, then user presets
    bool isBuiltin(const QString &name) const;
    QString currentName() const;
    void selectPreset(const QString &name); // Emits presetChosen
    // Actions behind the buttons (public so they can be driven without dialogs).
    bool saveCurrentAs(const QString &name);
    bool renameCurrent(const QString &newName);
    bool deleteCurrent();

    // Storage helpers.
    static QString sanitizedName(const QString &name);
    static QStringList userPresetNames(const QString &toolId);
    static QVariantMap userPreset(const QString &toolId, const QString &name);
    static void saveUserPreset(const QString &toolId, const QString &name, const QVariantMap &v);
    static void removeUserPreset(const QString &toolId, const QString &name);

signals:
    void presetChosen(const QVariantMap &values);

private:
    void rebuildCombo(const QString &select = {});
    void updateButtons();
    void promptSave();
    void promptRename();

    QString m_toolId;
    std::function<QVariantMap()> m_current;
    QVector<Preset> m_builtins;
    QComboBox *m_combo;
    QToolButton *m_save;
    QToolButton *m_rename;
    QToolButton *m_delete;
    bool m_updating = false;
};

} // namespace wp
