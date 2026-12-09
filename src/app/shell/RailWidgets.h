#pragma once

#include "core/Types.h"

#include <QToolButton>
#include <QWidget>

namespace wp {

class Document;

// Tool rail button that holds a flyout of more tools: draws a small corner
// triangle when `hasFlyout` is set.
class FlyoutToolButton : public QToolButton {
    Q_OBJECT

public:
    explicit FlyoutToolButton(QWidget *parent = nullptr);
    void setHasFlyout(bool on);
    bool hasFlyout() const { return m_flyout; }

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    bool m_flyout = false;
};

// Foreground / background colour chips at the bottom of the tool rail. The
// foreground is the current palette colour; the background is the previously
// used colour (or the paper colour). Click opens the Colour panel, X swaps.
class ColourChips : public QWidget {
    Q_OBJECT

public:
    explicit ColourChips(Document *doc, QWidget *parent = nullptr);

    ColorId backgroundId() const { return m_background; }
    QColor foregroundColour() const;
    QColor backgroundColour() const;
    // Makes the background colour the current one (and the current one the
    // background). No-op when there is no background colour yet.
    bool swap();

    QSize sizeHint() const override { return QSize(36, 40); }

signals:
    void clicked();

protected:
    void paintEvent(QPaintEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;

private:
    void onColourChanged(ColorId id);

    Document *m_doc;
    ColorId m_background = 0;
    ColorId m_last = 0;
    bool m_swapping = false;
};

} // namespace wp
