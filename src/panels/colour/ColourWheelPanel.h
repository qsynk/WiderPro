#pragma once

// The Colour panel: the wheel with its buttons in the corners, the number of
// the colour, recent colours, and on demand sliders, harmonies and masks.

#include "panels/PanelRegistry.h"
#include "widgets/colour/ColourWheel.h"

#include <QPointer>
#include <QTimer>
#include <QWidget>

class QHBoxLayout;
class QLabel;
class QLineEdit;

namespace wp {

class ColourSliders;
class ShadesGrid;
class RecentRow;

namespace kit {
    class Card;
    class IconButton;
}

class ColourWheelPanel : public QWidget {
    Q_OBJECT

public:
    ColourWheelPanel(const AppContext &ctx, QWidget *parent = nullptr);
    ~ColourWheelPanel() override;

    ColourWheel *wheel() const { return m_wheel; }
    ColourSliders *sliders() const { return m_sliders; }
    // Makes `color` the drawing colour. When the panel edits the palette, the
    // current swatch gets it instead, and with it all art drawn with the swatch.
    void applyColor(const QColor &color, bool finished);
    bool editsPalette() const { return m_editsPalette; }
    void setEditsPalette(bool on);
    int addHarmonySwatches(); // Adds all current harmony colours to the active palette (1 undo step)
    void openOptions();

protected:
    void resizeEvent(QResizeEvent *event) override;

private:
    void syncFromDocument();
    void showColour(const QColor &color); // On every control
    void pick(const QColor &color, bool finished);
    void rebuildHarmonyStrip();
    void updateNote();
    void setSlidersVisible(bool on);
    void loadOptions();

    AppContext m_ctx;
    bool m_updating = false;
    bool m_editsPalette = false;
    int m_editSerial = 0;

    QWidget *m_stage;
    ColourWheel *m_wheel;
    kit::IconButton *m_optionsBtn, *m_slidersBtn;
    QLineEdit *m_hex;
    RecentRow *m_recent;
    ShadesGrid *m_shades = nullptr;
    ColourSliders *m_sliders;
    QWidget *m_harmonyStrip;
    QHBoxLayout *m_harmonyLayout;
    QLabel *m_note;
    QPointer<kit::Card> m_card;
    QTimer m_settled; // The colour stayed the same for a moment: remember it
};

} // namespace wp
