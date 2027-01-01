#pragma once

#include "core/Palette.h"
#include "panels/PanelRegistry.h"
#include "panels/colour/ColourOps.h"

#include <QPointer>
#include <QWidget>

class QMenu;
class QScrollArea;

namespace wp {

class PaletteView;
class SwatchCard;

namespace kit {
    class Card;
    class IconButton;
    class PanelBar;
}

// The Palettes panel: every palette of the project below a bar of commands.
class ColourPanel : public QWidget {
    Q_OBJECT

public:
    ColourPanel(const AppContext &ctx, QWidget *parent = nullptr);
    ~ColourPanel() override;

    PaletteView *view() const { return m_view; }
    kit::PanelBar *bar() const { return m_bar; }
    SwatchCard *swatchCard() const;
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
    void addColour(Uid palette); // The current colour, into this palette
    bool keepCurrentColour(); // A freely chosen colour becomes a palette colour
    void sortBy(colourops::SortBy by);
    void setRows(bool rows);
    void openSwatchCard(Uid palette, ColorId id);
    void deleteColours(Uid palette, const QVector<ColorId> &ids);
    void replaceFrom(Uid palette, ColorId id); // Opens the Replace Colour card
    void collect(bool scene); // Colours of the layer or scene into a new palette

    // Tint controls (the sliders call these).
    colourops::TintParams tintParams() const { return m_tint; }
    void setTintParams(const colourops::TintParams &p);
    void openTintCard();
    int applyTint(); // Marked colours (2+) or the whole palette; one undo step

private:
    void refresh();
    void refreshView();
    void refreshKeepRow();
    const Palette *palette() const;
    QColor currentColour() const;
    void onCurrentColorChanged(ColorId id);
    void fillPaletteMenu(QMenu *menu);
    void showPaletteMenu(Uid palette, const QPoint &global);
    void showColourMenu(Uid palette, ColorId id, const QPoint &global);
    void message(const QString &text);
    QString nothingDone(const QString &otherwise) const; // Says so when the layer is locked
    kit::Card *card(QPointer<kit::Card> &slot);

    AppContext m_ctx;
    Uid m_palette = 0;

    kit::PanelBar *m_bar = nullptr;
    kit::IconButton *m_viewButton = nullptr;
    QWidget *m_keepRow = nullptr;
    QWidget *m_keepChip = nullptr;
    QScrollArea *m_scroll = nullptr;
    PaletteView *m_view = nullptr;
    QPointer<kit::Card> m_swatchCard;
    QPointer<kit::Card> m_tintCard;
    colourops::TintParams m_tint;
};

} // namespace wp
