#include "app/shell/PaletteSources.h"

#include "app/Preferences.h"
#include "app/Theme.h"
#include "app/prefs/SettingsCatalog.h"
#include "core/BrushLibrary.h"
#include "core/Scene.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>

namespace wp {

void addPaletteExtras(QVector<PaletteEntry> &entries, const Scene *scene)
{
    auto add = [&entries](PaletteEntry::Kind kind, const QString &key, const QString &title,
                   const QString &category, const QString &iconName) {
        PaletteEntry e;
        e.kind = kind;
        e.key = key;
        e.title = title;
        e.category = category;
        e.icon = icon(iconName);
        entries.push_back(e);
        return &entries.last();
    };
    for (const Setting &s : settingsCatalog()) {
        PaletteEntry *e = add(PaletteEntry::Kind::Setting, QStringLiteral("setting:") + s.id, s.label,
            s.section, QStringLiteral("actions/settings"));
        if (s.type == Setting::Type::Toggle)
            e->checked = s.get().toBool() ? 1 : 0;
    }
    BrushLibrary *lib = BrushLibrary::instance();
    for (const BrushGroup &group : lib->groups())
        for (const BrushPreset *p : lib->presets(group.id))
            add(PaletteEntry::Kind::Brush, QStringLiteral("brush:") + p->id, p->name, group.name,
                QStringLiteral("tools/brush"));
    if (scene)
        for (const Layer *layer : scene->layersInOrder())
            add(PaletteEntry::Kind::Layer, QStringLiteral("layer:%1").arg(layer->uid), layer->name,
                QCoreApplication::translate("wp::CommandPalette", "Layer"),
                QStringLiteral("actions/layer-drawing"));
    for (const QString &file : Preferences::instance()->recentFiles())
        if (QFileInfo::exists(file))
            add(PaletteEntry::Kind::File, QStringLiteral("file:") + file,
                QFileInfo(file).completeBaseName(),
                QDir::toNativeSeparators(QFileInfo(file).dir().dirName()),
                QStringLiteral("actions/folder"));
}

} // namespace wp
