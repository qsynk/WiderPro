#pragma once

#include "core/BrushPreset.h"

#include <QColor>
#include <QObject>
#include <QPointF>
#include <QSettings>
#include <QStringList>

namespace wp {

// What the program opens with ("startup/open").
enum class AtStart { Screen, Blank, LastFile };
AtStart atStart();
void setAtStart(AtStart at);

// Application-wide user preferences, stored with QSettings.
class Preferences : public QObject {
    Q_OBJECT

public:
    static Preferences *instance();

    // Appearance
    QString theme() const; // "dark", "light", "midnight"
    void setTheme(const QString &theme);
    bool touchControls() const; // Larger controls for pen and finger
    double uiScale() const; // Size of the interface (1.0 = default)
    void setUiScale(double scale);

    // Pen & tablet
    // Global pressure curve (stored as JSON in "pen/pressureCurve"). Older
    // versions stored a Bezier (pen/pressureC1/C2): migrated once, see
    // migrateLegacyPressure().
    ResponseCurve pressureCurve() const;
    void setPressureCurve(const ResponseCurve &curve);
    double mapPressure(double raw) const; // Raw pen pressure 0..1 through the curve
    // Converts the old Bezier keys to the curve key (idempotent; the
    // constructor calls it). Returns true when something was migrated.
    bool migrateLegacyPressure();
    // The pen in use (its device name): it may have a pressure curve of its own.
    void setPenDevice(const QString &name);
    QString penDevice() const { return m_penDevice; }
    bool hasDeviceCurve() const;
    void setDeviceCurveEnabled(bool on);
    // Lighter than this (raw, 0..0.5) counts as no pressure: against blobs
    // where the pen lands.
    double pressureThreshold() const;
    void setPressureThreshold(double threshold);
    // View pixels added to the pen's position (screen tablets).
    QPointF penOffset() const;
    void setPenOffset(const QPointF &offset);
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
    int undoMemoryMb() const; // Painted steps above this move to the disk
    void setUndoMemoryMb(int megabytes);

    // New drawings on an occupied cell overwrite it (true) or insert and push
    // the later cells down (false). Applied to every scene that opens.
    bool overwriteCells() const;
    void setOverwriteCells(bool on);
    // Key that flips the current layer's drawings while it is held down
    // (portable text of one key, "" = off).
    QString flipHoldKey() const;
    void setFlipHoldKey(const QString &key);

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
    void removeRecentFile(const QString &path); // Also unpins it
    // Pinned files stay in the list however old they are.
    QStringList pinnedFiles() const;
    void setPinned(const QString &path, bool on);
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
    mutable double m_uiScale = 0; // 0: not read yet
    mutable int m_touch = -1;
    Preferences();
    void set(const QString &key, const QVariant &value);
    void cachePressure() const;
    QSettings m_settings;
    mutable ResponseCurve m_pressure; // cached (mapPressure runs per tablet event)
    mutable bool m_pressureCached = false;
    mutable double m_threshold = 0;
    mutable QPointF m_offset;
    QString m_penDevice;
    QString curveKey() const;
};

} // namespace wp
