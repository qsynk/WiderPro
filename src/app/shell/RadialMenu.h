#pragma once

#include <QPointF>
#include <QStringList>
#include <QWidget>

class QSettings;

namespace wp {

class ToolManager;

// The tool ids in the 8 slots of the radial menu (slot 0 at the top, going
// clockwise). Saved in Preferences under "shell/radialSlots".
class RadialSlots {
public:
    static constexpr int kCount = 8;
    static QStringList defaults();
    // Always returns exactly kCount entries (missing ones come from the defaults).
    static QStringList load(const QSettings &settings);
    static void save(QSettings &settings, const QStringList &ids);
    // Copy of `slots` with slot `index` set to `toolId` (ignored when out of range).
    static QStringList assign(const QStringList &ids, int index, const QString &toolId);

    // Slot under a point relative to the menu centre, or -1 inside the dead
    // zone (radius <= innerRadius). Slot 0 is centred on "up".
    static int slotAt(const QPointF &fromCentre, double innerRadius);
};

// Pie of tools drawn over the canvas while Tab (or the pen button) is held.
// Move over a slot and release to choose it; right-click a slot to assign the
// current tool to it.
class RadialMenu : public QWidget {
    Q_OBJECT

public:
    RadialMenu(ToolManager *tools, QWidget *parent);

    void setSlots(const QStringList &ids);
    QStringList slotIds() const { return m_slots; }
    // Shows the pie centred at `centre` (parent coordinates).
    void openAt(const QPointF &centre);
    void close();
    bool isOpen() const { return isVisible(); }
    void setPointer(const QPointF &parentPos); // Hover feedback while a button is held
    // Slot under the pointer, or -1.
    int hoveredSlot() const { return m_hover; }
    // Chooses the hovered slot (if any) and closes. Returns the chosen tool id.
    QString chooseHovered();

signals:
    void toolChosen(const QString &toolId);
    void slotsChanged(const QStringList &ids);

protected:
    void paintEvent(QPaintEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;

private:
    static constexpr double kInner = 38;
    static constexpr double kOuter = 124;
    QPointF m_centre;
    int m_hover = -1;
    QStringList m_slots;
    ToolManager *m_tools;
};

} // namespace wp
