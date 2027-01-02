#include "app/Preferences.h"

#include "app/pen/PressureCalibration.h"

#include <QSettings>
#include <QTemporaryDir>
#include <QDir>
#include <QJsonDocument>
#include <QFileInfo>
#include <algorithm>
#include <QStandardPaths>

#include <cmath>

#include <memory>

namespace wp {

namespace {

    // For tests: settings in a folder that is deleted at the end, before
    // anything can read others.
    struct TestSettings {
        TestSettings()
        {
            if (qEnvironmentVariableIntValue("WIDERPRO_TEST_SETTINGS") != 1)
                return;
            m_dir = std::make_unique<QTemporaryDir>();
            QSettings::setDefaultFormat(QSettings::IniFormat);
            for (const auto format : { QSettings::IniFormat, QSettings::NativeFormat })
                QSettings::setPath(format, QSettings::UserScope, m_dir->path());
        }
        std::unique_ptr<QTemporaryDir> m_dir;
    } testSettings;

} // namespace

namespace {
const QString kPressureKey = QStringLiteral("pen/pressureCurve");
}

AtStart atStart()
{
    Preferences *p = Preferences::instance();
    // Older versions only stored whether the start screen was shown.
    const int old = p->value("welcome/showOnStartup", true).toBool() ? 0 : 1;
    return AtStart(std::clamp(p->value("startup/open", old).toInt(), 0, 2));
}

void setAtStart(AtStart at)
{
    Preferences::instance()->setValue("startup/open", int(at));
}

Preferences *Preferences::instance()
{
    static Preferences *prefs = new Preferences();
    return prefs;
}

Preferences::Preferences()
    : m_settings(QSettings::IniFormat, QSettings::UserScope, QStringLiteral("qsynk"),
          QStringLiteral("WiderPro"))
{
    migrateLegacyPressure();
}

void Preferences::set(const QString &key, const QVariant &value)
{
    if (m_settings.value(key) == value)
        return;
    m_settings.setValue(key, value);
    if (key.startsWith(QLatin1String("pen")))
        m_pressureCached = false;
    if (key == QLatin1String("appearance/uiScale"))
        m_uiScale = 0;
    else if (key == QLatin1String("interface/touch"))
        m_touch = -1;
    emit changed(key);
}

QVariant Preferences::value(const QString &key, const QVariant &def) const
{
    return m_settings.value(key, def);
}

void Preferences::setValue(const QString &key, const QVariant &value)
{
    set(key, value);
}

QString Preferences::theme() const
{
    return m_settings.value("appearance/theme", "dark").toString();
}

void Preferences::setTheme(const QString &theme)
{
    set("appearance/theme", theme);
}

double Preferences::uiScale() const
{
    // Asked for many thousand times while a workspace is laid out and painted.
    if (m_uiScale <= 0)
        m_uiScale = std::clamp(m_settings.value("appearance/uiScale", 1.0).toDouble(), 0.75, 2.0);
    return m_uiScale;
}

bool Preferences::touchControls() const
{
    if (m_touch < 0)
        m_touch = m_settings.value("interface/touch", false).toBool() ? 1 : 0;
    return m_touch != 0;
}

void Preferences::setUiScale(double scale)
{
    set("appearance/uiScale", scale);
}

bool Preferences::migrateLegacyPressure()
{
    const bool hasOld = m_settings.contains("pen/pressureC1") || m_settings.contains("pen/pressureC2");
    if (!hasOld)
        return false;
    if (!m_settings.contains(kPressureKey)) {
        const QPointF c1 = m_settings.value("pen/pressureC1", QPointF(0.33, 0.33)).toPointF();
        const QPointF c2 = m_settings.value("pen/pressureC2", QPointF(0.66, 0.66)).toPointF();
        const ResponseCurve curve = pressureCurveFromBezier(c1, c2);
        m_settings.setValue(kPressureKey,
            QString::fromUtf8(QJsonDocument(curve.toJson()).toJson(QJsonDocument::Compact)));
    }
    m_settings.remove("pen/pressureC1");
    m_settings.remove("pen/pressureC2");
    m_pressureCached = false;
    return true;
}

void Preferences::cachePressure() const
{
    if (m_pressureCached)
        return;
    const QByteArray json = m_settings.value(curveKey()).toString().toUtf8();
    m_threshold = std::clamp(m_settings.value("pen/threshold", 0.0).toDouble(), 0.0, 0.5);
    m_offset = m_settings.value("pen/offset").toPointF();
    m_pressure = ResponseCurve::fromJson(QJsonDocument::fromJson(json).array());
    m_pressureCached = true;
}

ResponseCurve Preferences::pressureCurve() const
{
    cachePressure();
    return m_pressure;
}

void Preferences::setPressureCurve(const ResponseCurve &curve)
{
    set(curveKey(),
        QString::fromUtf8(QJsonDocument(curve.toJson()).toJson(QJsonDocument::Compact)));
}

namespace {
    QString deviceCurveKey(QString device)
    {
        device.replace(QLatin1Char('/'), QLatin1Char(' ')).replace(QLatin1Char('\\'), QLatin1Char(' '));
        return QStringLiteral("penDevices/") + device;
    }
} // namespace

QString Preferences::curveKey() const
{
    return hasDeviceCurve() ? deviceCurveKey(m_penDevice) : kPressureKey;
}

void Preferences::setPenDevice(const QString &name)
{
    if (name == m_penDevice)
        return;
    m_penDevice = name;
    m_pressureCached = false;
}

bool Preferences::hasDeviceCurve() const
{
    return !m_penDevice.isEmpty() && m_settings.contains(deviceCurveKey(m_penDevice));
}

void Preferences::setDeviceCurveEnabled(bool on)
{
    if (m_penDevice.isEmpty() || on == hasDeviceCurve())
        return;
    if (on)
        m_settings.setValue(deviceCurveKey(m_penDevice), m_settings.value(kPressureKey).toString().isEmpty()
                ? QString::fromUtf8(QJsonDocument(ResponseCurve::linear().toJson()).toJson(QJsonDocument::Compact))
                : m_settings.value(kPressureKey).toString());
    else
        m_settings.remove(deviceCurveKey(m_penDevice));
    m_pressureCached = false;
    emit changed(kPressureKey);
}

double Preferences::pressureThreshold() const
{
    cachePressure();
    return m_threshold;
}

void Preferences::setPressureThreshold(double threshold)
{
    set("pen/threshold", std::clamp(threshold, 0.0, 0.5));
    m_pressureCached = false;
}

QPointF Preferences::penOffset() const
{
    cachePressure();
    return m_offset;
}

void Preferences::setPenOffset(const QPointF &offset)
{
    set("pen/offset", offset);
    m_pressureCached = false;
}

double Preferences::mapPressure(double raw) const
{
    if (!std::isfinite(raw))
        raw = 0.0;
    cachePressure();
    raw = std::clamp((raw - m_threshold) / (1.0 - m_threshold), 0.0, 1.0);
    return std::clamp(m_pressure.map(raw), 0.0, 1.0);
}

bool Preferences::useWintab() const
{
    return m_settings.value("pen/useWintab", false).toBool();
}

void Preferences::setUseWintab(bool on)
{
    set("pen/useWintab", on);
}

int Preferences::stabilizerMode() const
{
    return m_settings.value("pen/stabilizerMode", 1).toInt();
}

double Preferences::stabilizerAmount() const
{
    return m_settings.value("pen/stabilizerAmount", 0.3).toDouble();
}

void Preferences::setStabilizer(int mode, double amount)
{
    set("pen/stabilizerMode", mode);
    set("pen/stabilizerAmount", amount);
}

int Preferences::autosaveMinutes() const
{
    return m_settings.value("editing/autosaveMinutes", 5).toInt();
}

void Preferences::setAutosaveMinutes(int minutes)
{
    set("editing/autosaveMinutes", minutes);
}

int Preferences::undoLimit() const
{
    return m_settings.value("editing/undoLimit", 500).toInt();
}

int Preferences::undoMemoryMb() const
{
    return std::clamp(m_settings.value("editing/undoMemoryMb", 512).toInt(), 64, 16384);
}

void Preferences::setUndoMemoryMb(int megabytes)
{
    setValue(QStringLiteral("editing/undoMemoryMb"), std::clamp(megabytes, 64, 16384));
}

void Preferences::setUndoLimit(int limit)
{
    set("editing/undoLimit", limit);
}

bool Preferences::overwriteCells() const
{
    return m_settings.value("editing/overwriteCells", true).toBool();
}

void Preferences::setOverwriteCells(bool on)
{
    set("editing/overwriteCells", on);
}

QString Preferences::flipHoldKey() const
{
    return m_settings.value("editing/flipHoldKey", QStringLiteral("\\")).toString();
}

void Preferences::setFlipHoldKey(const QString &key)
{
    set("editing/flipHoldKey", key);
}

int Preferences::defaultWidth() const
{
    return m_settings.value("scene/width", 1920).toInt();
}

int Preferences::defaultHeight() const
{
    return m_settings.value("scene/height", 1080).toInt();
}

double Preferences::defaultFps() const
{
    return m_settings.value("scene/fps", 24.0).toDouble();
}

int Preferences::defaultFrameCount() const
{
    return m_settings.value("scene/frames", 48).toInt();
}

void Preferences::setSceneDefaults(int width, int height, double fps, int frames)
{
    set("scene/width", width);
    set("scene/height", height);
    set("scene/fps", fps);
    set("scene/frames", frames);
}

QColor Preferences::onionPreviousColor() const
{
    return m_settings.value("onion/previous", QColor(230, 60, 60)).value<QColor>();
}

QColor Preferences::onionNextColor() const
{
    return m_settings.value("onion/next", QColor(40, 170, 80)).value<QColor>();
}

void Preferences::setOnionColors(const QColor &previous, const QColor &next)
{
    set("onion/previous", previous);
    set("onion/next", next);
}

QStringList Preferences::recentFiles() const
{
    return m_settings.value("files/recent").toStringList();
}

void Preferences::addRecentFile(const QString &path)
{
    QStringList list = recentFiles();
    const QString abs = QFileInfo(path).absoluteFilePath();
    list.removeAll(abs);
    list.prepend(abs);
    while (list.size() > 30)
        list.removeLast();
    set("files/recent", list);
}

void Preferences::removeRecentFile(const QString &path)
{
    QStringList list = recentFiles();
    list.removeAll(path);
    set("files/recent", list);
    setPinned(path, false);
}

QStringList Preferences::pinnedFiles() const
{
    return m_settings.value("files/pinned").toStringList();
}

void Preferences::setPinned(const QString &path, bool on)
{
    QStringList list = pinnedFiles();
    list.removeAll(path);
    if (on)
        list.append(path);
    set("files/pinned", list);
}

void Preferences::clearRecentFiles()
{
    set("files/recent", QStringList());
}

QString Preferences::libraryFolder() const
{
    QString def = QDir(QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation))
                      .filePath("WiderPro Library");
    return m_settings.value("files/library", def).toString();
}

void Preferences::setLibraryFolder(const QString &path)
{
    if (path.isEmpty()) { // back to the default folder
        if (!m_settings.contains("files/library"))
            return;
        m_settings.remove("files/library");
        emit changed(QStringLiteral("files/library"));
        return;
    }
    set("files/library", path);
}

QString Preferences::lastDirectory() const
{
    return m_settings
        .value("files/lastDir", QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation))
        .toString();
}

void Preferences::setLastDirectory(const QString &dir)
{
    set("files/lastDir", dir);
}

} // namespace wp
