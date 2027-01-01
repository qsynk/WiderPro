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
    return kind == ProjectKind::Animation ? std::max(1, int(std::lround(seconds * fps))) : 1;
}

QString ScenePreset::describe(ProjectKind kind, int width, int height, double fps, double seconds)
{
    if (kind != ProjectKind::Animation)
        return QStringLiteral("%1 \u00d7 %2").arg(width).arg(height);
    const QString fpsText = fps == std::floor(fps) ? QString::number(int(fps))
                                                   : QString::number(fps, 'f', 2);
    return QCoreApplication::translate("wp::Welcome", "%1 \u00d7 %2 · %3 fps · %4 s")
        .arg(width)
        .arg(height)
        .arg(fpsText)
        .arg(seconds);
}

QVector<ScenePreset> scenePresets(ProjectKind kind)
{
    QVector<ScenePreset> list;
    auto add = [&list, kind](const char *id, const char *name, int w, int h) {
        ScenePreset p;
        p.id = QString::fromLatin1(id);
        p.name = QCoreApplication::translate("wp::Welcome", name);
        p.kind = kind;
        p.width = w;
        p.height = h;
        p.seconds = kind == ProjectKind::Animation ? 6.0 : 0.0;
        p.detail = ScenePreset::describe(kind, w, h, p.fps, p.seconds);
        list << p;
    };
    switch (kind) {
    case ProjectKind::Illustration:
        add("screen", QT_TRANSLATE_NOOP("wp::Welcome", "Screen"), 1920, 1080);
        add("a4", QT_TRANSLATE_NOOP("wp::Welcome", "A4"), 2480, 3508);
        add("a3", QT_TRANSLATE_NOOP("wp::Welcome", "A3"), 2339, 3307);
        add("square", QT_TRANSLATE_NOOP("wp::Welcome", "Square"), 2048, 2048);
        add("4k", QT_TRANSLATE_NOOP("wp::Welcome", "4K"), 3840, 2160);
        break;
    case ProjectKind::Animation:
        add("tv", QT_TRANSLATE_NOOP("wp::Welcome", "1080p"), 1920, 1080);
        add("film4k", QT_TRANSLATE_NOOP("wp::Welcome", "4K"), 3840, 2160);
        add("vertical", QT_TRANSLATE_NOOP("wp::Welcome", "Vertical"), 1080, 1920);
        break;
    case ProjectKind::Webtoon:
        add("w800", QT_TRANSLATE_NOOP("wp::Welcome", "800 wide"), 800, 2400);
        add("w1080", QT_TRANSLATE_NOOP("wp::Welcome", "1080 wide"), 1080, 2400);
        add("w1600", QT_TRANSLATE_NOOP("wp::Welcome", "1600 wide"), 1600, 2400);
        break;
    case ProjectKind::Slides:
        add("wide", QT_TRANSLATE_NOOP("wp::Welcome", "16:9"), 1920, 1080);
        add("classic", QT_TRANSLATE_NOOP("wp::Welcome", "4:3"), 1440, 1080);
        add("tall", QT_TRANSLATE_NOOP("wp::Welcome", "Vertical"), 1080, 1920);
        break;
    }
    ScenePreset custom = list.first();
    custom.id = QStringLiteral("custom");
    custom.name = QCoreApplication::translate("wp::Welcome", "Own size");
    custom.detail = QCoreApplication::translate("wp::Welcome", "Type it below");
    list << custom;
    return list;
}

namespace {
    const QString kOwnKey = QStringLiteral("welcome/presets");

    void saveOwn(const QVector<ScenePreset> &list)
    {
        QJsonArray array;
        for (const ScenePreset &p : list)
            array.append(QJsonObject { { "name", p.name }, { "kind", projectKindId(p.kind) },
                { "width", p.width }, { "height", p.height }, { "fps", p.fps }, { "seconds", p.seconds },
                { "vector", p.vector } });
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
        // Sizes saved before there were kinds were all for animation.
        p.kind = projectKindFromId(o.value("kind").toString());
        p.width = std::clamp(o.value("width").toInt(1920), 16, 16384);
        p.height = std::clamp(o.value("height").toInt(1080), 16, 16384);
        p.fps = std::clamp(o.value("fps").toDouble(24), 1.0, 240.0);
        p.seconds = std::clamp(o.value("seconds").toDouble(6), 0.0, 3600.0);
        p.vector = o.value("vector").toBool();
        p.detail = ScenePreset::describe(p.kind, p.width, p.height, p.fps, p.seconds);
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
