#pragma once

#include "app/welcome/ScenePresets.h"

#include <QWidget>

class QBoxLayout;
class QButtonGroup;
class QLabel;
class QLineEdit;
class QPushButton;
class QToolButton;

namespace wp {

class FlowGrid;
class RecentList;
class StartTile;
namespace kit {
    class PillRow;
}

// The first screen, filling the window: what to make (a drawing, an animation,
// a long strip, slides, or anything with all tools), its size, and below it what
// was worked on before.
class StartScreen : public QWidget {
    Q_OBJECT

public:
    explicit StartScreen(QWidget *parent = nullptr);

    // Reads the recent projects again. `canGoBack`: a project is open behind.
    void arrive(bool canGoBack);
    void chooseKind(ProjectKind kind);
    ProjectKind kind() const { return m_kind; }
    // An animation with all tools at once.
    void chooseEverything();
    void choosePreset(const ScenePreset &preset);
    // The fields. Sizes may be typed as sums ("1920*2"); false when a field is
    // not a number.
    bool currentSettings(ScenePreset *out) const;
    void create();
    void saveAsPreset(const QString &name);
    RecentList *recentList() const { return m_recent; }

signals:
    void createRequested(const wp::ScenePreset &preset);
    void openRequested(const QString &file);
    void recoverRequested(const QString &autosave);
    void browseRequested();
    void settingsRequested();
    void backRequested();
    // Dropped here: projects, pictures or brushes.
    void filesDropped(const QStringList &files);

protected:
    bool event(QEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dropEvent(QDropEvent *event) override;
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;

private:
    QVector<ScenePreset> offered() const;
    void fillSizes();
    void fill(const ScenePreset &preset);
    void typed();
    void remember(const ScenePreset &preset);
    void updateCreate();
    void updateRecent();

    ProjectKind m_kind = ProjectKind::Illustration;
    ScenePreset m_preset;
    bool m_canGoBack = false;
    QVector<StartTile *> m_kinds;
    StartTile *m_everything = nullptr;
    bool m_all = false;
    FlowGrid *m_sizes = nullptr, *m_fields = nullptr;
    QLineEdit *m_width = nullptr, *m_height = nullptr, *m_fps = nullptr, *m_seconds = nullptr,
              *m_search = nullptr;
    QWidget *m_fpsBox = nullptr, *m_secondsBox = nullptr;
    QLabel *m_heightLabel = nullptr, *m_empty = nullptr, *m_hint = nullptr;
    kit::PillRow *m_layer = nullptr;
    QPushButton *m_create = nullptr, *m_back = nullptr;
    RecentList *m_recent = nullptr;
    QWidget *m_before = nullptr; // The recent projects with their search
    QBoxLayout *m_numbers = nullptr; // The fields and Create, below each other in a narrow window
};

} // namespace wp
