#include "core/BrushLibrary.h"
#include "io/brushes/SutReader.h"
#include "io/brushes/AbrReader.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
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

    // A tip mask from any image: its alpha if it has one, else dark = paint.
    QImage maskFromImage(const QImage &source)
    {
        QImage img = source;
        if (img.width() > 1024 || img.height() > 1024)
            img = img.scaled(1024, 1024, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        QImage mask(img.size(), QImage::Format_Grayscale8);
        const QImage argb = img.convertToFormat(QImage::Format_ARGB32);
        // The alpha channel is the shape only when it actually carries one (some pixel is not
        // opaque, same rule as the Brush Settings dialog); an opaque image is dark = paint.
        bool alpha = false;
        if (img.hasAlphaChannel())
            for (int y = 0; y < argb.height() && !alpha; ++y) {
                const auto *in = reinterpret_cast<const QRgb *>(argb.constScanLine(y));
                for (int x = 0; x < argb.width(); ++x)
                    if (qAlpha(in[x]) < 255) {
                        alpha = true;
                        break;
                    }
            }
        for (int y = 0; y < argb.height(); ++y) {
            const auto *in = reinterpret_cast<const QRgb *>(argb.constScanLine(y));
            uchar *out = mask.scanLine(y);
            for (int x = 0; x < argb.width(); ++x) {
                const int gray = qGray(in[x]);
                out[x] = uchar(alpha ? qAlpha(in[x]) : 255 - gray);
            }
        }
        return mask;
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
    m_groups = builtinBrushGroups();
    m_builtins.clear();
    for (BrushPreset p : builtinBrushPresets()) {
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
    return { QCoreApplication::translate("wp::Brush", "Brushes (*.wpbrush *.abr *.sut *.sutg *.png *.jpg *.jpeg *.bmp *.tif *.tiff)"),
        QCoreApplication::translate("wp::Brush", "WiderPro brush (*.wpbrush)"),
        QCoreApplication::translate("wp::Brush", "Photoshop brushes (*.abr)"),
        QCoreApplication::translate("wp::Brush", "Clip Studio brushes (*.sut *.sutg)"),
        QCoreApplication::translate("wp::Brush", "Image as brush tip (*.png *.jpg *.jpeg *.bmp *.tif *.tiff)") };
}

QStringList BrushLibrary::importFile(const QString &path, QString *error)
{
    const QString suffix = QFileInfo(path).suffix().toLower();
    if (suffix == QLatin1String("sut") || suffix == QLatin1String("sutg"))
        return importSutFile(path, this, nullptr, error);
    if (suffix == QLatin1String("wpbrush")) {
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly) || f.size() > 64 * 1024 * 1024) {
            if (error)
                *error = f.errorString();
            return {};
        }
        auto preset = BrushPreset::fromJson(QJsonDocument::fromJson(f.readAll()).object(), error);
        if (!preset)
            return {};
        if (this->preset(preset->id)) // Importing the same file twice: a copy
            preset->id.clear();
        return { addPreset(*preset) };
    }
    if (suffix == QLatin1String("abr")) {
        const AbrFile abr = readAbrFile(path);
        if (abr.tips.isEmpty()) {
            if (error)
                *error = abr.error;
            return {};
        }
        const QString groupName = QFileInfo(path).completeBaseName();
        QStringList ids;
        int n = 0;
        for (const AbrTip &tip : abr.tips) {
            ++n;
            BrushPreset p = BrushPreset::defaultPen();
            p.id.clear();
            p.name = tip.name.isEmpty() ? QStringLiteral("%1 %2").arg(groupName).arg(n) : tip.name;
            p.group = groupName;
            p.tip.shape = BrushTip::Shape::Image;
            p.tip.image = tip.image;
            p.spacing = tip.spacing > 0.0 ? std::clamp(tip.spacing, 0.02, 4.0) : 0.25;
            p.size = std::clamp(double(std::max(tip.image.width(), tip.image.height())), 8.0, 300.0);
            ids.push_back(addPresetQuiet(p));
        }
        emit presetsChanged(); // Once for the whole file, not once per tip
        return ids;
    }
    QImageReader reader(path);
    if (reader.canRead()) {
        const QSize size = reader.size();
        if (size.isValid() && qint64(size.width()) * size.height() > 64LL * 1024 * 1024) {
            if (error)
                *error = QCoreApplication::translate("wp::Brush", "The image is too large.");
            return {};
        }
        const QImage img = reader.read();
        if (img.isNull()) {
            if (error)
                *error = reader.errorString();
            return {};
        }
        BrushPreset p = BrushPreset::defaultPen();
        p.id.clear();
        p.name = QFileInfo(path).completeBaseName();
        p.group = QString::fromLatin1(brushgroup::Decoration);
        p.tip.shape = BrushTip::Shape::Image;
        p.tip.image = maskFromImage(img);
        p.spacing = 0.25;
        p.size = std::clamp(double(std::max(img.width(), img.height())), 8.0, 200.0);
        return { addPreset(p) };
    }
    if (error)
        *error = QCoreApplication::translate("wp::Brush", "Unsupported brush file: %1")
                     .arg(QFileInfo(path).fileName());
    return {};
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
