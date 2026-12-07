#pragma once

#include <QColor>
#include <QIcon>
#include <QString>

namespace wp {

// Colours of the current UI theme. Panels should use these (or the
// QPalette) instead of hard-coded colours so every theme looks right.
struct ThemeColors {
    QColor window; // Main background
    QColor panel; // Dock/panel background
    QColor panelAlt; // Alternating rows, headers
    QColor base; // Inputs, lists
    QColor border;
    QColor text;
    QColor textDim;
    QColor accent; // Selection, current frame, active tool
    QColor accentText; // Text on accent
    QColor pasteboard; // Canvas area outside the stage
    QColor keyframe; // Timeline keyframe diamonds
    QColor exposure; // Timeline exposure blocks
    QColor warning;
    bool dark = true;
};

class Theme {
public:
    static QStringList available(); // "dark", "light", "midnight"
    static QString displayName(const QString &theme);
    static void apply(const QString &theme); // Palette + stylesheet on qApp
    static const ThemeColors &colors();
    static QString current();
};

// Loads ":/icons/<name>.svg" recoloured for the current theme. Icons are
// drawn with #d0d4dc strokes; that colour is replaced by the theme text colour
// (and the accent colour for the "on" state).
QIcon icon(const QString &name);
void clearIconCache();

} // namespace wp
