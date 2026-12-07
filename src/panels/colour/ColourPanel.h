#pragma once

#include "core/Palette.h"
#include "panels/PanelRegistry.h"
#include "panels/colour/ColourOps.h"

#include <QPointer>
#include <QWidget>

class QLabel;
class QListWidget;
class QScrollArea;
class QToolButton;

namespace wp {

class ColourEditor;
class SwatchView;
class SliderSpin;
class OptionsForm;

// Colour panel: palettes, swatches, colour editor, tint and recolour.
class ColourPanel : public QWidget {
    Q_OBJECT

public:
    ColourPanel(const AppContext &ctx, QWidget *parent = nullptr);

    ColourEditor *editor() const { return m_editor; }
    SwatchView *swatchView() const { return m_swatches; }
    QListWidget *paletteList() const { return m_paletteList; }
    Uid currentPalette() const { return m_palette; }
    void setCurrentPalette(Uid uid);

    // Actions (also reachable through the buttons and menus).
    void newPalette();
    void clonePalette();
    void duplicatePalette();
    void deletePalette();
    void movePalette(int delta);
    void importPalette();
    void exportPalette();
    void addSwatchFromEditor();
    void setListMode(bool list);
    void showRecolourDialog();

    // Tint controls (the sliders call these).
    colourops::TintParams tintParams() const { return m_tint; }
    void setTintParams(const colourops::TintParams &p);
    void setTintPreview(bool on);
    int applyTint(); // Selected swatches (2+) or the whole palette; one undo step

private:
    void refresh();
    void refreshPalettes();
    void refreshSwatches();
    void loadEditor();
    const Palette *palette() const;
    void onEditorEdited(const Swatch &s, bool finished);
    void onSwatchContext(ColorId id, const QPoint &globalPos);
    void onCurrentColorChanged(ColorId id);
    void updateTintNote();
    QToolButton *makeButton(const QString &iconName, const QString &fallback, const QString &tip);
    QWidget *sectionHeader(const QString &title, QWidget *trailing = nullptr);

    AppContext m_ctx;
    Uid m_palette = 0;
    bool m_updating = false;
    int m_editSerial = 0;

    QScrollArea *m_scroll = nullptr;
    QListWidget *m_paletteList = nullptr;
    SwatchView *m_swatches = nullptr;
    ColourEditor *m_editor = nullptr;
    QToolButton *m_upBtn = nullptr, *m_downBtn = nullptr, *m_delBtn = nullptr;
    QToolButton *m_gridBtn = nullptr, *m_listBtn = nullptr;

    // Tint
    QToolButton *m_tintToggle = nullptr;
    QWidget *m_tintBody = nullptr;
    QLabel *m_tintNote = nullptr;
    QVector<SliderSpin *> m_tintSliders;
    colourops::TintParams m_tint;
    bool m_tintPreview = true;
};

} // namespace wp
