#include "app/Preferences.h"

#include <QDir>
#include <QFileInfo>
#include <QStandardPaths>

#include <cmath>

namespace wp {

Preferences *Preferences::instance()
{
    static Preferences *prefs = new Preferences();
    return prefs;
}

Preferences::Preferences()
    : m_settings(QSettings::IniFormat, QSettings::UserScope, QStringLiteral("qsynk"),
          QStringLiteral("WiderPro"))
{
}

void Preferences::set(const QString &key, const QVariant &value)
{
    if (m_settings.value(key) == value)
        return;
    m_settings.setValue(key, value);
    if (key.startsWith(QLatin1String("pen/pressureC")))
        m_pressureCached = false;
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

bool Preferences::flatToolbar() const
{
    return m_settings.value("appearance/flatToolbar", false).toBool();
}

void Preferences::setFlatToolbar(bool flat)
{
    set("appearance/flatToolbar", flat);
}

double Preferences::uiScale() const
{
    return std::clamp(m_settings.value("appearance/uiScale", 1.0).toDouble(), 0.75, 2.0);
}

void Preferences::setUiScale(double scale)
{
    set("appearance/uiScale", scale);
}

QPointF Preferences::pressureControl1() const
{
    cachePressure();
    return m_c1;
}

QPointF Preferences::pressureControl2() const
{
    cachePressure();
    return m_c2;
}

void Preferences::cachePressure() const
{
    if (m_pressureCached)
        return;
    m_c1 = m_settings.value("pen/pressureC1", QPointF(0.33, 0.33)).toPointF();
    m_c2 = m_settings.value("pen/pressureC2", QPointF(0.66, 0.66)).toPointF();
    m_pressureCached = true;
}

void Preferences::setPressureCurve(const QPointF &c1, const QPointF &c2)
{
    set("pen/pressureC1", c1);
    set("pen/pressureC2", c2);
}

double Preferences::mapPressure(double raw) const
{
    raw = std::clamp(raw, 0.0, 1.0);
    cachePressure();
    const QPointF c1 = m_c1, c2 = m_c2;
    // Solve x(t) = raw on the Bezier (x is monotonic for control x in [0,1]).
    auto bez = [](double p1, double p2, double t) {
        const double u = 1 - t;
        return 3 * u * u * t * p1 + 3 * u * t * t * p2 + t * t * t;
    };
    double lo = 0, hi = 1, t = raw;
    for (int i = 0; i < 30; ++i) {
        const double x = bez(c1.x(), c2.x(), t);
        if (std::abs(x - raw) < 1e-4)
            break;
        (x < raw ? lo : hi) = t;
        t = (lo + hi) / 2;
    }
    return std::clamp(bez(c1.y(), c2.y(), t), 0.0, 1.0);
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

void Preferences::setUndoLimit(int limit)
{
    set("editing/undoLimit", limit);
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
    while (list.size() > 12)
        list.removeLast();
    set("files/recent", list);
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
