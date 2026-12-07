#pragma once

#include "core/Palette.h"

#include <QSet>
#include <QWidget>

namespace wp {

// Grid (wrapping) or list of swatches with selection, current-colour ring,
// drag-to-reorder and a context-menu request.
class SwatchView : public QWidget {
    Q_OBJECT

public:
    enum class Mode { Grid, List };

    explicit SwatchView(QWidget *parent = nullptr);

    void setSwatches(const QVector<Swatch> &swatches);
    const QVector<Swatch> &swatches() const { return m_swatches; }
    void setCurrent(ColorId id);
    ColorId current() const { return m_current; }
    void setMode(Mode mode);
    Mode mode() const { return m_mode; }

    // Multi-selection (ctrl/shift click) used by Tint. Always contains the clicked swatch.
    const QSet<ColorId> &selection() const { return m_selection; }
    void setSelection(const QSet<ColorId> &sel);

    int indexAt(const QPoint &p) const; // -1 when none
    QRect itemRect(int index) const;

    bool hasHeightForWidth() const override { return true; }
    int heightForWidth(int w) const override;
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override { return { 60, 40 }; }

signals:
    void swatchClicked(wp::ColorId id);
    void swatchDoubleClicked(wp::ColorId id);
    void contextMenuRequested(wp::ColorId id, const QPoint &globalPos); // id 0 = empty area
    void moveRequested(int from, int to); // `to` is the final index after the move
    void deleteRequested(wp::ColorId id);
    void selectionChanged();

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void mouseReleaseEvent(QMouseEvent *e) override;
    void mouseDoubleClickEvent(QMouseEvent *e) override;
    void contextMenuEvent(QContextMenuEvent *e) override;
    void keyPressEvent(QKeyEvent *e) override;
    bool event(QEvent *e) override;
    void leaveEvent(QEvent *e) override;

private:
    int cell() const { return 28; }
    int gap() const { return 4; }
    int columns(int w) const;
    int dropIndexAt(const QPoint &p) const;

    QVector<Swatch> m_swatches;
    ColorId m_current = 0;
    Mode m_mode = Mode::Grid;
    QSet<ColorId> m_selection;
    int m_hover = -1;
    int m_pressIndex = -1;
    QPoint m_pressPos;
    bool m_dragging = false;
    int m_dropIndex = -1;
    int m_anchor = -1;
};

} // namespace wp
