#pragma once

#include "core/Document.h"
#include "panels/PanelRegistry.h"

#include <QPointer>
#include <QWidget>

class QCheckBox;
class QComboBox;
class QToolButton;

namespace wp {

class SliderSpin;

// Krita-style row of vertical bars for the offsets -N ... -1, 0, +1 ... +N.
// Drag across the bars to set the opacity of each onion skin offset; the
// centre marks the current drawing. Right-click resets to the automatic fade.
class OnionOffsetBars : public QWidget {
    Q_OBJECT

public:
    explicit OnionOffsetBars(QWidget *parent = nullptr);
    // `previous`/`next` are the counts of skins; the opacity vectors may be
    // shorter (missing offsets show the automatic fade).
    void setSettings(const OnionSkinSettings &s);
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override { return { 120, 56 }; }

    // Opacity of the bar for `offset` (negative = previous, 1.. = next).
    double opacityAt(int offset) const;
    // Pure helpers, also used by tests: set one offset in the settings (fills
    // earlier offsets with the automatic fade values first).
    static void setOffsetOpacity(OnionSkinSettings &s, int offset, double opacity);
    static double effectiveOpacity(const OnionSkinSettings &s, int offset);

signals:
    // Emitted while dragging with the offset and new opacity.
    void offsetOpacityChanged(int offset, double opacity);
    void resetRequested();

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;

private:
    int slotCount() const { return m_settings.previous + m_settings.next + 1; }
    QRectF slotRect(int slot) const;
    int offsetOfSlot(int slot) const { return slot - m_settings.previous; }
    void setFromPos(const QPointF &pos);

    OnionSkinSettings m_settings;
};

// Onion skin and light table settings. Every widget has an objectName
// (onionEnabled, onionPrevious, ...) and edits apply live to the document.
class OnionSkinPanel : public QWidget {
    Q_OBJECT

public:
    OnionSkinPanel(const AppContext &ctx, QWidget *parent = nullptr);

    // Applies a change to the onion skin settings (the widgets call this).
    void applyOnion(const std::function<void(OnionSkinSettings &)> &fn);
    void applyView(const std::function<void(ViewOptions &)> &fn);

private:
    void refresh();

    QPointer<Document> m_doc;
    bool m_updating = false;
    QCheckBox *m_enabled = nullptr;
    SliderSpin *m_prev = nullptr;
    SliderSpin *m_next = nullptr;
    QComboBox *m_count = nullptr;
    SliderSpin *m_opacity = nullptr;
    SliderSpin *m_falloff = nullptr;
    QComboBox *m_order = nullptr;
    QComboBox *m_ghost = nullptr;
    SliderSpin *m_shiftX = nullptr;
    SliderSpin *m_shiftY = nullptr;
    QWidget *m_shiftReset = nullptr;
    QComboBox *m_mode = nullptr;
    OnionOffsetBars *m_bars = nullptr;
    QComboBox *m_filter = nullptr;
    QCheckBox *m_allLayers = nullptr;
    QCheckBox *m_cycle = nullptr;
    QCheckBox *m_registered = nullptr;
    QWidget *m_prevColor = nullptr;
    QWidget *m_nextColor = nullptr;
    QCheckBox *m_lightTable = nullptr;
    SliderSpin *m_lightOpacity = nullptr;
};

} // namespace wp
