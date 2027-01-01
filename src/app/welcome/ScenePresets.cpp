#include "app/welcome/ScenePresets.h"

#include "app/Preferences.h"

#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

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
         << make("film4k", QT_TRANSLATE_NOOP("wp::Welcome", "4K film"), 3840, 2160, 24, 6)
         << make("film", QT_TRANSLATE_NOOP("wp::Welcome", "Film 2K"), 2048, 1080, 24, 6)
         << make("cinema", QT_TRANSLATE_NOOP("wp::Welcome", "Cinema scope"), 2048, 858, 24, 6)
         << make("square", QT_TRANSLATE_NOOP("wp::Welcome", "Square"), 1080, 1080, 24, 6)
         << make("a4", QT_TRANSLATE_NOOP("wp::Welcome", "A4 paper, 300 dpi"), 3508, 2480, 24, 1)
         << make("a3", QT_TRANSLATE_NOOP("wp::Welcome", "A3 paper, 200 dpi"), 3307, 2339, 24, 1);
    ScenePreset custom;
    custom.id = QStringLiteral("custom");
    custom.name = QCoreApplication::translate("wp::Welcome", "Custom...");
    custom.detail = QCoreApplication::translate("wp::Welcome", "Choose size, rate and length");
    list << custom;
    return list;
}

namespace {
    const QString kOwnKey = QStringLiteral("welcome/presets");

    void saveOwn(const QVector<ScenePreset> &list)
    {
        QJsonArray array;
        for (const ScenePreset &p : list)
            array.append(QJsonObject { { "name", p.name }, { "width", p.width }, { "height", p.height },
                { "fps", p.fps }, { "seconds", p.seconds }, { "vector", p.vector } });
        Preferences::instance()->setValue(kOwnKey,
            QString::fromUtf8(QJsonDocument(array).toJson(QJsonDocument::Compact)));
    }
} // namespace

QVector<ScenePreset> ownScenePresets()
{
    QVector<ScenePreset> list;
    const QByteArray json = Preferences::instance()->value(kOwnKey).toString().toUtf8();
    for (const QJsonValue &value : QJsonDocument::fromJson(json).array()) {
        const QJsonObject o = value.toObject();
        ScenePreset p;
        p.name = o.value("name").toString();
        p.id = QStringLiteral("own.") + p.name;
        p.width = std::clamp(o.value("width").toInt(1920), 16, 16384);
        p.height = std::clamp(o.value("height").toInt(1080), 16, 16384);
        p.fps = std::clamp(o.value("fps").toDouble(24), 1.0, 240.0);
        p.seconds = std::clamp(o.value("seconds").toDouble(6), 0.01, 3600.0);
        p.vector = o.value("vector").toBool();
        p.detail = ScenePreset::describe(p.width, p.height, p.fps, p.seconds);
        if (!p.name.isEmpty())
            list << p;
    }
    return list;
}

void addOwnScenePreset(const ScenePreset &preset)
{
    removeOwnScenePreset(preset.name);
    QVector<ScenePreset> list = ownScenePresets();
    list << preset;
    saveOwn(list);
}

void removeOwnScenePreset(const QString &name)
{
    QVector<ScenePreset> list = ownScenePresets();
    list.removeIf([&name](const ScenePreset &p) { return p.name == name; });
    saveOwn(list);
}

} // namespace wp
