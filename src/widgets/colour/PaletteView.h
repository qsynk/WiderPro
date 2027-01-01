#pragma once

#include "core/Palette.h"

#include <QBasicTimer>
#include <QSet>
#include <QWidget>

namespace wp {

// All palettes one below the other: a header line each and under it the colours
// as a wrapping grid (or as rows). Only what is visible is painted, so a
// palette with a thousand colours scrolls as easily as a small one.
class PaletteView : public QWidget {
    Q_OBJECT

public:
    explicit PaletteView(QWidget *parent = nullptr);

    void setPalettes(const QVector<Palette> &palettes);
    const QVector<Palette> &palettes() const { return m_palettes; }
    void setCurrentColour(ColorId id);
    void setChosenPalette(Uid uid);
    Uid chosenPalette() const { return m_chosen; }
    void setRows(bool rows);
    bool rows() const { return m_rows; }
    void setFilter(const QString &text); // Matches colour names and hex
    void setFolded(Uid palette, bool folded);
    bool isFolded(Uid palette) const { return m_folded.contains(palette); }

    // The colours marked with Ctrl or Shift (all of one palette).
    const QSet<ColorId> &selection() const { return m_selection; }
    void setSelection(const QSet<ColorId> &ids);

    // Geometry in widget coordinates; empty when the thing is not shown.
    QRect headerRect(Uid palette) const;
    QRect swatchRect(Uid palette, ColorId id) const;
    QRect plusRect(Uid palette) const;
    int visibleCount(Uid palette) const;

    bool hasHeightForWidth() const override { return true; }
    int heightForWidth(int width) const override;
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

signals:
    void paletteChosen(wp::Uid palette);
    void colourClicked(wp::Uid palette, wp::ColorId id);
    void colourActivated(wp::Uid palette, wp::ColorId id); // Double click
    void addRequested(wp::Uid palette);
    void colourMenuRequested(wp::Uid palette, wp::ColorId id, const QPoint &global);
    void paletteMenuRequested(wp::Uid palette, const QPoint &global); // 0: beside the palettes
    void paletteRenamed(wp::Uid palette, const QString &name);
    // Colours dragged to `index` of a palette (of the same or another one).
    void coloursMoved(wp::Uid from, const QVector<wp::ColorId> &ids, wp::Uid to, int index);
    void paletteMoved(wp::Uid palette, int index);
    void removeRequested(wp::Uid palette, const QVector<wp::ColorId> &ids);
    void selectionChanged();

protected:
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void changeEvent(QEvent *event) override;
    void timerEvent(QTimerEvent *event) override;
    bool event(QEvent *event) override;

private:
    enum class Part { None, Header, Fold, Menu, Swatch, Plus };
    struct Block {
        int top = 0, header = 0, body = 0, bottom = 0;
        QVector<int> shown; // Indices of the swatches that are shown
        bool plus = false;
    };
    struct Hit {
        Part part = Part::None;
        int palette = -1;
        int slot = -1; // Index into Block::shown
    };
    struct Drop {
        int palette = -1;
        int index = -1;
    };

    void relayout();
    int layOut(int width, QVector<Block> *blocks, int *columns, int *cellWidth) const;
    QRect cellRect(const Block &b, int slot) const;
    int paletteIndex(Uid uid) const;
    Hit hit(const QPoint &pos) const;
    Drop dropAt(const QPoint &pos) const;
    void paintHeader(QPainter &p, int palette, const QRect &r) const;
    void paintColour(QPainter &p, int palette, int slot, const QRect &r) const;
    void editName(int palette);
    void setHover(const Hit &h);
    void select(int palette, int slot, Qt::KeyboardModifiers mods);
    void endDrag();

    QVector<Palette> m_palettes;
    QVector<Block> m_blocks;
    int m_columns = 1;
    int m_cell = 26;
    bool m_rows = false;
    QString m_filter;
    QSet<Uid> m_folded;
    ColorId m_current = 0;
    Uid m_chosen = 0;
    QSet<ColorId> m_selection;
    Uid m_selectionPalette = 0;
    bool m_marked = false; // Marked with Ctrl or Shift, so Delete takes them
    ColorId m_anchor = 0;
    Hit m_hover;
    Hit m_press;
    QPoint m_pressPos;
    bool m_dragging = false;
    Drop m_drop;
    int m_dropPalette = -1; // Where a dragged palette would go
    QBasicTimer m_scroll;
    int m_scrollStep = 0;
};

} // namespace wp
