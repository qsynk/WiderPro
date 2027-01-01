#pragma once

#include <QHash>
#include <QPointer>
#include <QStringList>
#include <QVector>
#include <QWidget>

class QScrollArea;
class QVBoxLayout;

namespace wp {

class ColourChips;
class BarCustomiser;
class Document;
class Tool;
class ToolManager;

namespace kit {
    class Card;
    class IconButton;
}

// The options of the current tool: shown beside the tool strip in a card, and
// in the Tool Options panel. Follows the tool and its changes.
class ToolOptionsView : public QWidget {
    Q_OBJECT

public:
    explicit ToolOptionsView(ToolManager *tools, QWidget *parent = nullptr);
    // Tools offered as a row above the options, such as line, rectangle, ellipse.
    void setSiblings(const QStringList &toolIds);
    // The card is as high as its content up to this; a panel (0) fills its place.
    void setMaximumContentHeight(int height);
    QSize sizeHint() const override;

signals:
    void contentChanged();

private:
    void setTool(Tool *tool);
    void scheduleRebuild();
    void rebuild();

    QPointer<ToolManager> m_tools;
    QPointer<Tool> m_tool;
    QStringList m_siblings;
    QWidget *m_head = nullptr;
    QScrollArea *m_scroll;
    QMetaObject::Connection m_changed;
    int m_maxHeight = 0;
    bool m_pending = false;
};

// One place in the strip. It shows the tool of its family that was used last.
struct ToolSlot {
    QString id; // "shapes"
    QStringList tools;
};

// The slim column of tools at the left. A click chooses the tool; a click on
// the tool that is already chosen opens its options in a card.
class ToolStrip : public QWidget {
    Q_OBJECT

public:
    ToolStrip(Document *doc, ToolManager *tools, QWidget *parent = nullptr);

    static QVector<ToolSlot> defaultSlots();
    const QVector<ToolSlot> &toolSlots() const { return m_slots; }
    // The tool a slot stands for now.
    QString toolOf(const QString &slotId) const { return m_shown.value(slotId); }
    kit::IconButton *button(const QString &slotId) const { return m_buttons.value(slotId); }
    // Opens the options of the current tool, or closes them.
    void toggleOptions();
    bool optionsOpen() const;
    // Hiding, moving and adding buttons.
    BarCustomiser *customiser() const { return m_customiser; }

    QSize sizeHint() const override;

signals:
    void colourRequested(QWidget *anchor);

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    void rebuild();
    void followTool(Tool *tool);
    void openOptions(const QString &slotId);
    const ToolSlot *slotOf(const QString &toolId) const;
    void updateButton(const QString &slotId);
    // The tools of a family that fit the kind of project.
    QStringList offered(const ToolSlot &slot) const;
    void followKind();

    Document *m_doc;
    ToolManager *m_tools;
    QVector<ToolSlot> m_slots;
    QHash<QString, QString> m_shown;
    QHash<QString, kit::IconButton *> m_buttons;
    QVBoxLayout *m_layout;
    ColourChips *m_chips = nullptr;
    BarCustomiser *m_customiser = nullptr;
    QPointer<kit::Card> m_card;
    QPointer<ToolOptionsView> m_view;
};

} // namespace wp
