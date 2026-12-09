#include "app/welcome/ScenePresets.h"

#include <QCoreApplication>

#include <algorithm>
#include <cmath>

namespace wp {

int ScenePreset::frameCount() const
{
    return std::max(1, int(std::lround(seconds * fps)));
}

QString ScenePreset::describe(int width, int height, double fps, double seconds)
{
    const QString fpsText = fps == std::floor(fps) ? QString::number(int(fps))
                                                   : QString::number(fps, 'f', 2);
    return QCoreApplication::translate("wp::Welcome", "%1 × %2 · %3 fps · %4 s")
        .arg(width)
        .arg(height)
        .arg(fpsText)
        .arg(seconds);
}

QVector<ScenePreset> scenePresets()
{
    auto make = [](const char *id, const char *name, int w, int h, double fps, double seconds) {
        ScenePreset p;
        p.id = QString::fromLatin1(id);
        p.name = QCoreApplication::translate("wp::Welcome", name);
        p.width = w;
        p.height = h;
        p.fps = fps;
        p.seconds = seconds;
        p.detail = ScenePreset::describe(w, h, fps, seconds);
        return p;
    };
    QVector<ScenePreset> list;
    list << make("tv", QT_TRANSLATE_NOOP("wp::Welcome", "TV anime"), 1920, 1080, 24, 6)
         << make("layout", QT_TRANSLATE_NOOP("wp::Welcome", "Layout A4 @ 200 dpi"), 2338, 1653, 24, 6)
         << make("vertical", QT_TRANSLATE_NOOP("wp::Welcome", "Vertical short"), 1080, 1920, 24, 6)
         << make("film4k", QT_TRANSLATE_NOOP("wp::Welcome", "4K film"), 3840, 2160, 24, 6);
    ScenePreset custom;
    custom.id = QStringLiteral("custom");
    custom.name = QCoreApplication::translate("wp::Welcome", "Custom...");
    custom.detail = QCoreApplication::translate("wp::Welcome", "Choose size, rate and length");
    list << custom;
    return list;
}

} // namespace wp
