#pragma once

#include "app/welcome/ScenePresets.h"

#include <QDialog>

class QCheckBox;
class QListWidget;

namespace wp {

class Scene;

// Start screen: new-scene presets, recent files with thumbnails, quick tips.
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

private:
    void chooseCustom();
    void finish(Action action);

    Action m_action = Action::None;
    ScenePreset m_preset;
    QString m_path;
    QListWidget *m_recent = nullptr;
    QCheckBox *m_showOnStartup = nullptr;
};

} // namespace wp
