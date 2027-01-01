#pragma once

#include <QColor>
#include <QIcon>
#include <QObject>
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
    // Semantic colours of the animation workflow (DESIGN-v2 section 2).
    QColor breakdown; // Breakdown drawings
    QColor inbetween; // In-betweens
    QColor traceRed; // Colour-trace lines
    QColor traceBlue;
    QColor traceGreen;
    bool dark = true;
};

class Theme {
public:
    static QStringList available(); // "dark", "light", "midnight"
    static QString displayName(const QString &theme);
    static void apply(const QString &theme); // Palette + stylesheet on qApp
    static const ThemeColors &colors();
    static QString current();
    // The accent colour can be turned to any hue (-1: the theme's own). Both
    // are saved and take effect at once.
    static int accentHue();
    static void setAccentHue(int hue);
    static QColor accentForHue(int hue); // In the strength of the current theme
    // Point size of the interface text (0: the system's).
    static int fontSize();
    static void setFontSize(int points);
};

// Emits themeChanged() after Theme::apply(), so widgets can re-fetch icons
// (wp::icon() results are recoloured per theme) and repaint custom drawing.
class ThemeNotifier : public QObject {
    Q_OBJECT

public:
    static ThemeNotifier *instance();

signals:
    void themeChanged();
};

// Loads ":/icons/<name>.svg" recoloured for the current theme. Icons are
// drawn with #d0d4dc strokes; that colour is replaced by the theme text colour
// (and the accent colour for the "on" state).
QIcon icon(const QString &name);
void clearIconCache();

} // namespace wp
