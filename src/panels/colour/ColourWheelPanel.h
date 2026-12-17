#pragma once

// Dockable Colour Wheel panel (G41 HSV/HLS ring + G167 harmony modes & gamut masks).

#include "panels/PanelRegistry.h"
#include "widgets/colour/ColourWheel.h"

#include <QWidget>

class QCheckBox;
class QComboBox;
class QHBoxLayout;
class QLabel;
class QPushButton;
class QToolButton;

namespace wp {

class SliderSpin;

class ColourWheelPanel : public QWidget {
    Q_OBJECT

public:
    ColourWheelPanel(const AppContext &ctx, QWidget *parent = nullptr);

    ColourWheel *wheel() const { return m_wheel; }
    void applyColor(const QColor &color, bool finished);
    int addHarmonySwatches(); // Adds all current harmony colours to the active palette (1 undo step)

private:
    void syncFromDocument();
    void rebuildHarmonyStrip();
    void updateReadout();
    void applyThemeStyling();

    AppContext m_ctx;
    bool m_updating = false;
    int m_editSerial = 0;

    ColourWheel *m_wheel = nullptr;
    QToolButton *m_hsvBtn = nullptr;
    QToolButton *m_hlsBtn = nullptr;
    QToolButton *m_squareBtn = nullptr;
    QToolButton *m_triBtn = nullptr;
    QLabel *m_swatchChip = nullptr;
    QLabel *m_readout = nullptr;
    QLabel *m_note = nullptr;

    QComboBox *m_harmonyCombo = nullptr;
    QWidget *m_harmonyStrip = nullptr;
    QHBoxLayout *m_harmonyLayout = nullptr;
    QPushButton *m_addHarmonyBtn = nullptr;

    QComboBox *m_gamutCombo = nullptr;
    SliderSpin *m_gamutRot = nullptr;
    QCheckBox *m_gamutConstrain = nullptr;
};

} // namespace wp
