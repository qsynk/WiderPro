#pragma once

// Which of the two ways Windows offers to read a pen tablet is used: Windows
// Ink (the system's own) or Wintab (the tablet maker's driver). Decided before
// the application starts.

#include <QString>

class QSettings;

namespace wp::tabletdriver {

// "auto", "ink" or "wintab"; the older switch "pen/useWintab" still counts.
QString chosen(const QSettings &settings);
// Automatic takes Wintab only when a Wintab driver is installed and Windows
// itself knows of no pen.
bool wintab(const QString &choice, bool wintabInstalled, bool windowsKnowsAPen);
// The answer on this computer (false on other systems).
bool useWintab(const QSettings &settings);

} // namespace wp::tabletdriver
