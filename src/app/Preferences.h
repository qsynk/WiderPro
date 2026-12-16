#pragma once

#include <QColor>
#include <QObject>
#include <QPointF>
#include <QSettings>
#include <QStringList>

namespace wp {

// Application-wide user preferences, stored with QSettings.
class Preferences : public QObject {
    Q_OBJECT

public:
    static Preferences *instance();

    // Appearance
    QString theme() const; // "dark", "light", "midnight"
    void setTheme(const QString &theme);
    bool flatToolbar() const; // Every tool as its own button (no flyouts)
    void setFlatToolbar(bool flat);
    double uiScale() const; // Extra icon scale for the toolbars (1.0 = default)
    void setUiScale(double scale);

    // Pen & tablet
    // Pressure curve: cubic Bezier from (0,0) to (1,1) through two control points.
    QPointF pressureControl1() const;
    QPointF pressureControl2() const;
    void setPressureCurve(const QPointF &c1, const QPointF &c2);
    double mapPressure(double raw) const;
    bool useWintab() const; // Windows only; takes effect after restart
    void setUseWintab(bool on);
    int stabilizerMode() const; // 0 none, 1 average, 2 pull string
    double stabilizerAmount() const; // 0..1
    void setStabilizer(int mode, double amount);

    // Editing
    int autosaveMinutes() const; // 0 = off
    void setAutosaveMinutes(int minutes);
    int undoLimit() const;
    void setUndoLimit(int limit);

    // New scenes
    int defaultWidth() const;
    int defaultHeight() const;
    double defaultFps() const;
    int defaultFrameCount() const;
    void setSceneDefaults(int width, int height, double fps, int frames);

    // Onion skin colours
    QColor onionPreviousColor() const;
    QColor onionNextColor() const;
    void setOnionColors(const QColor &previous, const QColor &next);

    // Files
    QStringList recentFiles() const;
    void addRecentFile(const QString &path);
    void clearRecentFiles();
    QString libraryFolder() const;
    void setLibraryFolder(const QString &path);
    QString lastDirectory() const;
    void setLastDirectory(const QString &dir);

    QSettings &settings() { return m_settings; }
    QVariant value(const QString &key, const QVariant &def = {}) const;
    void setValue(const QString &key, const QVariant &value);

signals:
    void changed(const QString &key);

private:
    Preferences();
    void set(const QString &key, const QVariant &value);
    void cachePressure() const;
    QSettings m_settings;
    mutable QPointF m_c1, m_c2; // cached pressure curve (mapPressure runs per tablet event)
    mutable bool m_pressureCached = false;
};

} // namespace wp
