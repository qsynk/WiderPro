#pragma once

#include <QString>
#include <QVector>

namespace wp {

// A "New scene" preset of the welcome screen.
struct ScenePreset {
    QString id; // "tv", "layout", "vertical", "film4k", "custom"
    QString name; // Translated
    QString detail; // "1920 × 1080 · 24 fps · 6 s"
    int width = 1920;
    int height = 1080;
    double fps = 24.0;
    double seconds = 6.0;

    int frameCount() const;
    bool isCustom() const { return id == QLatin1String("custom"); }
    static QString describe(int width, int height, double fps, double seconds);
};

// The built-in presets in display order; the last one is "Custom...".
QVector<ScenePreset> scenePresets();

} // namespace wp
