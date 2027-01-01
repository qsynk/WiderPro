#pragma once

#include "core/Pages.h"

#include <QString>
#include <QVector>

namespace wp {

// A size of the start screen, and what is made from it.
struct ScenePreset {
    QString id; // "tv", "screen", "w800", "custom", "own.<name>"
    QString name; // Translated
    QString detail; // "1920 × 1080 · 24 fps · 6 s"
    ProjectKind kind = ProjectKind::Animation;
    int width = 1920;
    int height = 1080;
    double fps = 24.0;
    double seconds = 6.0;
    bool vector = false; // The first drawing layer holds lines, not pixels
    bool everything = false; // Opens in the workspace with all tools

    int frameCount() const; // 1 for everything that does not move
    bool isCustom() const { return id == QLatin1String("custom"); }
    static QString describe(ProjectKind kind, int width, int height, double fps, double seconds);
};

// The built-in sizes of a kind of project; the last one is "Own size".
QVector<ScenePreset> scenePresets(ProjectKind kind);

// The user's own sizes, saved with the preferences. Their ids start "own.".
QVector<ScenePreset> ownScenePresets();
void addOwnScenePreset(const ScenePreset &preset); // Same name: replaced
void removeOwnScenePreset(const QString &name);

} // namespace wp
