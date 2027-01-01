#pragma once

#include "app/welcome/ScenePresets.h"

#include <QDialog>

class QLineEdit;
class QListWidget;

namespace wp {

class Scene;
namespace kit {
    class PillRow;
}

// Start screen: a new scene from a tile or from typed sizes, and the recent
// files as pictures.
class WelcomeDialog : public QDialog {
    Q_OBJECT

public:
    enum class Action {
        None,
        NewScene,
        OpenFile,
        OpenDialog,
    };

    explicit WelcomeDialog(QWidget *parent = nullptr);

    Action action() const { return m_action; }
    ScenePreset preset() const { return m_preset; } // For Action::NewScene
    QString path() const { return m_path; } // For Action::OpenFile

    // Thumbnails of saved scenes live in the app data folder.
    static QString thumbnailPath(const QString &sceneFile);
    static void saveThumbnail(const Scene &scene, int frame, const QString &sceneFile);
    static QStringList tips();

    // The new-scene fields. Sizes may be typed as sums ("1920*2").
    void choosePreset(const ScenePreset &preset);
    bool currentSettings(ScenePreset *out) const; // False when a field is not a number
    void create();
    void saveAsPreset(const QString &name);
    // Recent files.
    void setSearch(const QString &text);
    void setSortByName(bool byName);
    QStringList shownFiles() const; // Pinned first
    void setPinned(const QString &file, bool on);
    void removeRecent(const QString &file);

private:
    void finish(Action action);
    void fillTiles();
    void fillRecent();
    void updateCreate();

    Action m_action = Action::None;
    ScenePreset m_preset;
    QString m_path;
    bool m_byName = false;
    QListWidget *m_tiles = nullptr, *m_recent = nullptr;
    QLineEdit *m_width = nullptr, *m_height = nullptr, *m_fps = nullptr, *m_seconds = nullptr,
              *m_search = nullptr;
    kit::PillRow *m_layer = nullptr;
    QWidget *m_create = nullptr, *m_empty = nullptr;
};

} // namespace wp
