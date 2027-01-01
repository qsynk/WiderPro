#include "core/BrushLibrary.h"
#include "core/BrushShapes.h"
#include "io/brushes/BrushImport.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonObject>
#include <QJsonDocument>
#include <QSaveFile>
#include <QSettings>
#include <QStandardPaths>
#include <QUuid>

#include <algorithm>

namespace wp {

namespace {
    QString defaultUserFolder()
    {
        return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
            + QStringLiteral("/brushes");
    }

    bool isReservedWindowsName(const QString &stem)
    {
        static const QStringList reserved = { "CON", "PRN", "AUX", "NUL", "COM1", "COM2", "COM3",
            "COM4", "COM5", "COM6", "COM7", "COM8", "COM9", "LPT1", "LPT2", "LPT3", "LPT4",
            "LPT5", "LPT6", "LPT7", "LPT8", "LPT9" };
        return reserved.contains(stem.section(QLatin1Char('.'), 0, 0).toUpper());
    }

    // File name of a preset. Ids that are already plain keep their name; anything that had to
    // be altered (unsafe characters, Windows device names, over-long) gets a hash of the exact
    // id appended so that "a b" and "a_b" never share a file.
    QString fileNameFor(const QString &id)
    {
        QString safe = id;
        bool changed = false;
        for (QChar &c : safe)
            if (!(c.isLetterOrNumber() || c == QLatin1Char('-') || c == QLatin1Char('_')
                    || c == QLatin1Char('.'))) {
                c = QLatin1Char('_');
                changed = true;
            }
        if (safe.isEmpty() || safe.startsWith(QLatin1Char('.')) || safe.endsWith(QLatin1Char('.'))
            || isReservedWindowsName(safe) || safe.size() > 120) {
            changed = true;
            if (safe.size() > 120)
                safe.truncate(120);
            if (safe.isEmpty() || safe.startsWith(QLatin1Char('.')))
                safe.prepend(QLatin1Char('_'));
            if (safe.endsWith(QLatin1Char('.')))
                safe.chop(1);
            if (isReservedWindowsName(safe))
                safe.prepend(QLatin1Char('_'));
        }
        if (changed) {
            const QByteArray h = QCryptographicHash::hash(id.toUtf8(), QCryptographicHash::Sha1);
            safe += QLatin1Char('-') + QString::fromLatin1(h.toHex().left(10));
        }
        return safe + QStringLiteral(".wpbrush");
    }

    // Before the hash suffix existed every unsafe character became '_' with no suffix. Files saved
    // under that name are still loaded (by their JSON id), so delete/reset/modified checks must
    // find them. Returns the path only when the file exists and really holds this id (the same
    // name can belong to a different id, e.g. "a b" and "a_b").
    QString legacyFileFor(const QString &folder, const QString &id)
    {
        QString safe = id;
        for (QChar &c : safe)
            if (!(c.isLetterOrNumber() || c == QLatin1Char('-') || c == QLatin1Char('_')
                    || c == QLatin1Char('.')))
                c = QLatin1Char('_');
        const QString name = safe + QStringLiteral(".wpbrush");
        if (name == fileNameFor(id))
            return {};
        const QString path = QDir(folder).filePath(name);
        QFile f(path);
        if (!f.exists() || !f.open(QIODevice::ReadOnly) || f.size() > 64 * 1024 * 1024)
            return {};
        const auto preset = BrushPreset::fromJson(QJsonDocument::fromJson(f.readAll()).object());
        return preset && preset->id == id ? path : QString();
    }

    // Same store as the tools' settings (ToolManager, PresetBar): the ini file, not the registry.
    QSettings appSettings()
    {
        return QSettings(QSettings::IniFormat, QSettings::UserScope, QStringLiteral("qsynk"),
            QStringLiteral("WiderPro"));
    }
} // namespace

BrushLibrary *BrushLibrary::instance()
{
    static BrushLibrary *library = new BrushLibrary;
    return library;
}

BrushLibrary::BrushLibrary()
    : m_userFolder(defaultUserFolder())
{
    loadBuiltins();
    loadUserPresets();
    QSettings settings = appSettings();
    settings.beginGroup(QStringLiteral("brushes/current"));
    for (const QString &tool : settings.childKeys())
        m_current.insert(tool, settings.value(tool).toString());
}

void BrushLibrary::loadBuiltins()
{
    m_groups = builtinBrushGroups() + natureBrushGroups();
    m_builtins.clear();
    const QVector<BrushPreset> shipped = builtinBrushPresets() + natureBrushPresets();
    for (BrushPreset p : shipped) {
        p.builtin = true;
        m_builtins.push_back(std::make_shared<BrushPreset>(p));
    }
}

void BrushLibrary::loadUserPresets()
{
    m_presets.clear();
    for (const auto &b : m_builtins)
        m_presets.push_back(std::make_shared<BrushPreset>(*b));
    QDir dir(m_userFolder);
    const QStringList files
        = dir.entryList({ QStringLiteral("*.wpbrush") }, QDir::Files, QDir::Name);
    for (const QString &name : files) {
        QFile f(dir.filePath(name));
        if (!f.open(QIODevice::ReadOnly) || f.size() > 64 * 1024 * 1024)
            continue;
        const auto preset = BrushPreset::fromJson(QJsonDocument::fromJson(f.readAll()).object());
        if (!preset)
            continue;
        auto existing = std::find_if(m_presets.begin(), m_presets.end(),
            [&](const auto &p) { return p->id == preset->id; });
        if (existing != m_presets.end()) {
            const bool wasBuiltin = (*existing)->builtin;
            **existing = *preset; // A changed built-in, or a duplicate file
            (*existing)->builtin = wasBuiltin;
        } else {
            m_presets.push_back(std::make_shared<BrushPreset>(*preset));
        }
    }
    // Groups used by user presets but not built in.
    for (const auto &p : m_presets) {
        const bool known = std::any_of(
            m_groups.begin(), m_groups.end(), [&](const BrushGroup &g) { return g.id == p->group; });
        if (!known)
            m_groups.push_back({ p->group, p->group, QStringLiteral("tools/brush") });
    }
    loadGroups();
}

void BrushLibrary::loadGroups()
{
    QFile f(QDir(m_userFolder).filePath(QStringLiteral("groups.json")));
    if (!f.open(QIODevice::ReadOnly) || f.size() > 1024 * 1024)
        return;
    const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
    const QJsonArray own = o.value("groups").toArray();
    for (const QJsonValue &v : own) {
        const QString id = v.toObject().value("id").toString().left(64);
        const QString name = v.toObject().value("name").toString().left(100);
        if (id.isEmpty() || name.isEmpty() || !isUserGroup(id))
            continue;
        auto it = std::find_if(m_groups.begin(), m_groups.end(), [&](const BrushGroup &g) { return g.id == id; });
        if (it == m_groups.end())
            m_groups.push_back({ id, name, QStringLiteral("tools/brush") });
        else
            it->name = name;
    }
    // The stored order first; groups it does not know keep their place after.
    QVector<BrushGroup> sorted;
    const QJsonArray order = o.value("order").toArray();
    for (const QJsonValue &v : order) {
        const QString id = v.toString();
        for (qsizetype i = 0; i < m_groups.size(); ++i)
            if (m_groups[i].id == id) {
                sorted.push_back(m_groups.takeAt(i));
                break;
            }
    }
    m_groups = sorted + m_groups;
}

void BrushLibrary::saveGroups() const
{
    QJsonArray own, order;
    for (const BrushGroup &g : m_groups) {
        order.append(g.id);
        if (isUserGroup(g.id))
            own.append(QJsonObject { { "id", g.id }, { "name", g.name } });
    }
    if (!QDir().mkpath(m_userFolder))
        return;
    QSaveFile f(QDir(m_userFolder).filePath(QStringLiteral("groups.json")));
    if (f.open(QIODevice::WriteOnly)) {
        f.write(QJsonDocument(QJsonObject { { "groups", own }, { "order", order } }).toJson());
        f.commit();
    }
}

bool BrushLibrary::isUserGroup(const QString &id) const
{
    const QVector<BrushGroup> shipped = builtinBrushGroups() + natureBrushGroups();
    return !id.isEmpty()
        && std::none_of(shipped.begin(), shipped.end(), [&](const BrushGroup &g) { return g.id == id; });
}

QString BrushLibrary::addGroup(const QString &name)
{
    const QString clean = name.trimmed().left(100);
    if (clean.isEmpty())
        return {};
    const QString id = QStringLiteral("group-") + QUuid::createUuid().toString(QUuid::WithoutBraces);
    m_groups.push_back({ id, clean, QStringLiteral("tools/brush") });
    saveGroups();
    emit presetsChanged();
    return id;
}

bool BrushLibrary::renameGroup(const QString &id, const QString &name)
{
    const QString clean = name.trimmed().left(100);
    if (clean.isEmpty() || !isUserGroup(id))
        return false;
    for (BrushGroup &g : m_groups)
        if (g.id == id) {
            g.name = clean;
            saveGroups();
            emit presetsChanged();
            return true;
        }
    return false;
}

bool BrushLibrary::removeGroup(const QString &id)
{
    if (!isUserGroup(id))
        return false;
    const auto it = std::find_if(m_groups.begin(), m_groups.end(), [&](const BrushGroup &g) { return g.id == id; });
    if (it == m_groups.end())
        return false;
    m_groups.erase(it);
    for (const auto &p : m_presets)
        if (p->group == id) {
            p->group = QString::fromLatin1(brushgroup::Decoration);
            saveUserPreset(*p);
        }
    saveGroups();
    emit presetsChanged();
    return true;
}

bool BrushLibrary::moveGroup(const QString &id, int newIndex)
{
    for (qsizetype i = 0; i < m_groups.size(); ++i)
        if (m_groups[i].id == id) {
            m_groups.move(i, std::clamp<qsizetype>(newIndex, 0, m_groups.size() - 1));
            saveGroups();
            emit presetsChanged();
            return true;
        }
    return false;
}

void BrushLibrary::setUserFolder(const QString &folder)
{
    m_userFolder = folder;
    loadUserPresets();
    emit presetsChanged();
}

QVector<BrushGroup> BrushLibrary::groups() const
{
    return m_groups;
}

QVector<const BrushPreset *> BrushLibrary::presets(const QString &group) const
{
    QVector<const BrushPreset *> out;
    for (const auto &p : m_presets)
        if (p->group == group)
            out.push_back(p.get());
    return out;
}

QVector<const BrushPreset *> BrushLibrary::allPresets() const
{
    QVector<const BrushPreset *> out;
    for (const auto &p : m_presets)
        out.push_back(p.get());
    return out;
}

const BrushPreset *BrushLibrary::preset(const QString &id) const
{
    for (const auto &p : m_presets)
        if (p->id == id)
            return p.get();
    return nullptr;
}

const BrushPreset *BrushLibrary::builtinPreset(const QString &id) const
{
    for (const auto &p : m_builtins)
        if (p->id == id)
            return p.get();
    return nullptr;
}

bool BrushLibrary::isModifiedBuiltin(const QString &id) const
{
    return builtinPreset(id)
        && (QFile::exists(QDir(m_userFolder).filePath(fileNameFor(id)))
            || !legacyFileFor(m_userFolder, id).isEmpty());
}

bool BrushLibrary::saveUserPreset(const BrushPreset &preset, QString *error) const
{
    if (!QDir().mkpath(m_userFolder)) {
        if (error)
            *error = QCoreApplication::translate("wp::Brush", "Cannot create %1.").arg(m_userFolder);
        return false;
    }
    QSaveFile f(QDir(m_userFolder).filePath(fileNameFor(preset.id)));
    if (!f.open(QIODevice::WriteOnly)) {
        if (error)
            *error = f.errorString();
        return false;
    }
    f.write(QJsonDocument(preset.toJson()).toJson(QJsonDocument::Compact));
    if (!f.commit()) {
        if (error)
            *error = f.errorString();
        return false;
    }
    // Migrate: the preset now lives under its current file name only.
    const QString legacy = legacyFileFor(m_userFolder, preset.id);
    if (!legacy.isEmpty())
        QFile::remove(legacy);
    return true;
}

QString BrushLibrary::addPreset(BrushPreset preset)
{
    const QString id = addPresetQuiet(std::move(preset));
    emit presetsChanged();
    return id;
}

QStringList BrushLibrary::addPresets(const QVector<BrushPreset> &presets, int *unsaved)
{
    QStringList ids;
    QString error;
    int failed = 0;
    for (const BrushPreset &preset : presets) {
        ids.push_back(addPresetQuiet(preset));
        if (!m_lastSaveError.isEmpty()) {
            error = m_lastSaveError;
            ++failed;
        }
    }
    m_lastSaveError = error;
    if (unsaved)
        *unsaved = failed;
    if (!ids.isEmpty())
        emit presetsChanged();
    return ids;
}

QString BrushLibrary::addPresetQuiet(BrushPreset preset)
{
    if (preset.id.isEmpty() || this->preset(preset.id))
        preset.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    preset.builtin = false;
    if (preset.name.isEmpty())
        preset.name = QCoreApplication::translate("wp::Brush", "Brush");
    QString saveError;
    if (!saveUserPreset(preset, &saveError)) {
        m_lastSaveError = saveError;
        qWarning("Could not save brush \"%s\": %s", qPrintable(preset.name), qPrintable(saveError));
    } else {
        m_lastSaveError.clear();
    }
    m_presets.push_back(std::make_shared<BrushPreset>(preset));
    if (!std::any_of(m_groups.begin(), m_groups.end(),
            [&](const BrushGroup &g) { return g.id == preset.group; }))
        m_groups.push_back({ preset.group, preset.group, QStringLiteral("tools/brush") });
    return preset.id;
}

bool BrushLibrary::updatePreset(const BrushPreset &preset)
{
    for (auto &p : m_presets) {
        if (p->id != preset.id)
            continue;
        const bool builtin = p->builtin;
        *p = preset;
        p->builtin = builtin;
        QString saveError;
        if (!saveUserPreset(*p, &saveError)) {
            m_lastSaveError = saveError;
            qWarning("Could not save brush \"%s\": %s", qPrintable(p->name), qPrintable(saveError));
        } else {
            m_lastSaveError.clear();
        }
        emit presetChanged(preset.id);
        return true;
    }
    return false;
}

bool BrushLibrary::removePreset(const QString &id)
{
    for (int i = 0; i < m_presets.size(); ++i) {
        if (m_presets[i]->id != id)
            continue;
        if (m_presets[i]->builtin)
            return false;
        QFile::remove(QDir(m_userFolder).filePath(fileNameFor(id)));
        if (const QString legacy = legacyFileFor(m_userFolder, id); !legacy.isEmpty())
            QFile::remove(legacy);
        m_presets.removeAt(i);
        emit presetsChanged();
        return true;
    }
    return false;
}

bool BrushLibrary::resetPreset(const QString &id)
{
    const BrushPreset *original = builtinPreset(id);
    if (!original)
        return false;
    QFile::remove(QDir(m_userFolder).filePath(fileNameFor(id)));
    if (const QString legacy = legacyFileFor(m_userFolder, id); !legacy.isEmpty())
        QFile::remove(legacy);
    for (auto &p : m_presets)
        if (p->id == id)
            *p = *original;
    emit presetChanged(id);
    emit presetsChanged();
    return true;
}

bool BrushLibrary::movePreset(const QString &id, int newIndex)
{
    int from = -1;
    for (int i = 0; i < m_presets.size(); ++i)
        if (m_presets[i]->id == id)
            from = i;
    if (from < 0)
        return false;
    // newIndex counts within the preset's group.
    const QString group = m_presets[from]->group;
    QVector<int> positions;
    for (int i = 0; i < m_presets.size(); ++i)
        if (m_presets[i]->group == group)
            positions.push_back(i);
    newIndex = std::clamp(newIndex, 0, int(positions.size()) - 1);
    const int to = positions[newIndex];
    if (to == from)
        return true;
    auto item = m_presets.takeAt(from);
    m_presets.insert(to, item);
    emit presetsChanged();
    return true;
}

bool BrushLibrary::exportPreset(const QString &id, const QString &path, QString *error) const
{
    const BrushPreset *p = preset(id);
    if (!p) {
        if (error)
            *error = QCoreApplication::translate("wp::Brush", "Unknown brush.");
        return false;
    }
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly)) {
        if (error)
            *error = f.errorString();
        return false;
    }
    BrushPreset copy = *p;
    copy.builtin = false;
    f.write(QJsonDocument(copy.toJson()).toJson(QJsonDocument::Indented));
    if (!f.commit()) {
        if (error)
            *error = f.errorString();
        return false;
    }
    return true;
}

QStringList BrushLibrary::importFilters()
{
    return { QCoreApplication::translate("wp::Brush",
                 "Brushes (*.wpbrush *.wpbrushset *.abr *.sut *.sutg *.brush *.brushset *.gbr *.gih *.kpp "
                 "*.bundle *.zip *.png *.jpg *.jpeg *.bmp *.tif *.tiff)"),
        QCoreApplication::translate("wp::Brush", "WiderPro brushes (*.wpbrush *.wpbrushset)"),
        QCoreApplication::translate("wp::Brush", "Photoshop brushes (*.abr)"),
        QCoreApplication::translate("wp::Brush", "Clip Studio brushes (*.sut *.sutg)"),
        QCoreApplication::translate("wp::Brush", "Procreate brushes (*.brush *.brushset)"),
        QCoreApplication::translate("wp::Brush", "GIMP brushes (*.gbr *.gih)"),
        QCoreApplication::translate("wp::Brush", "Krita presets and bundles (*.kpp *.bundle)"),
        QCoreApplication::translate("wp::Brush", "Image as brush tip (*.png *.jpg *.jpeg *.bmp *.tif *.tiff)") };
}

QStringList BrushLibrary::importFile(const QString &path, QString *error)
{
    const BrushImport read = importBrushes(path);
    m_lastImportNotes = read.notes;
    if (read.brushes.isEmpty()) {
        if (error)
            *error = read.error;
        return {};
    }
    int unsaved = 0;
    QVector<BrushPreset> presets = read.brushes;
    for (BrushPreset &p : presets)
        if (preset(p.id)) // Importing the same file twice: a copy
            p.id.clear();
    const QStringList ids = addPresets(presets, &unsaved);
    if (unsaved)
        m_lastImportNotes << QCoreApplication::translate("wp::Brush", "Could not be saved: %1")
                                 .arg(m_lastSaveError);
    return ids;
}

bool BrushLibrary::exportSet(
    const QStringList &ids, const QString &path, const QString &name, QString *error) const
{
    QVector<BrushPreset> brushes;
    for (const QString &id : ids)
        if (const BrushPreset *p = preset(id)) {
            brushes.push_back(*p);
            brushes.last().builtin = false;
        }
    if (brushes.isEmpty()) {
        if (error)
            *error = QCoreApplication::translate("wp::Brush", "Unknown brush.");
        return false;
    }
    QSaveFile f(path);
    const QByteArray data = writeBrushSet(brushes, name);
    if (!f.open(QIODevice::WriteOnly) || f.write(data) != data.size() || !f.commit()) {
        if (error)
            *error = f.errorString();
        return false;
    }
    return true;
}

QString BrushLibrary::currentPresetId(const QString &toolId, const QString &fallbackGroup) const
{
    const QString id = m_current.value(toolId);
    if (!id.isEmpty() && preset(id))
        return id;
    const auto list = presets(fallbackGroup);
    return list.isEmpty() ? QString() : list.first()->id;
}

void BrushLibrary::setCurrentPresetId(const QString &toolId, const QString &presetId)
{
    if (m_current.value(toolId) == presetId)
        return;
    m_current.insert(toolId, presetId);
    QSettings settings = appSettings();
    settings.setValue(QStringLiteral("brushes/current/") + toolId, presetId);
    emit currentPresetChanged(toolId, presetId);
}

} // namespace wp
