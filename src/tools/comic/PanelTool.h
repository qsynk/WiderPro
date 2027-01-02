#pragma once

#include "comic/Panels.h"
#include "tools/Tool.h"

#include <QPointer>

namespace wp {

// Drag on empty paper to make a panel. Draw a line through panels to cut them,
// drag a side or a corner to reshape them; the panels beside follow.
class PanelTool : public Tool {
    Q_OBJECT

public:
    PanelTool();

    QString id() const override { return QStringLiteral("panel"); }
    QString name() const override { return tr("Panel"); }
    Category category() const override { return Category::Shapes; }
    int order() const override { return 90; }
    QKeySequence defaultShortcut() const override { return QKeySequence(QStringLiteral("Alt+P")); }
    QString description() const override
    {
        return tr("Drag to make a panel. Draw a line through panels to cut them.");
    }

    void activate() override;
    void deactivate() override;
    void press(const ToolEvent &e) override;
    void move(const ToolEvent &e) override;
    void release(const ToolEvent &e) override;
    bool keyPress(QKeyEvent *e) override;
    bool wantsKey(const QKeyEvent *e) const override;
    void cancel() override;
    bool handleEditAction(EditAction action) override;
    void paintOverlay(QPainter &p, const CanvasView &view) override;
    QWidget *createOptionsWidget(QWidget *parent) override;
    void saveSettings(QSettings &s) const override;
    void loadSettings(QSettings &s) override;

    // The chosen panels (their folders).
    QVector<Uid> selected() const { return m_selected; }
    comic::Gaps &gaps() { return m_gaps; }
    comic::Frame &look() { return m_look; }
    void joinSelected();
    void removeSelected();
    void addLayout(const QString &id);

private:
    enum class Grab { None, New, Cut, Edge, Corner, Move };
    struct Hit {
        Grab grab = Grab::None;
        Uid panel = 0;
        int index = 0;
    };

    Hit hitAt(const ToolEvent &e) const;
    // The page new frames go on.
    QRectF page() const;
    QPointF snapped(const QPointF &p, Uid except) const;
    QPointF straightened(const QPointF &from, const QPointF &to, bool force) const;
    // The frames as the drag would leave them.
    QVector<comic::Panel> dragged() const;
    void choose(const QVector<Uid> &panels);
    // The options changed: the chosen panels take the look.
    void restyle(bool finished);
    void prune();

    comic::Frame m_look;
    comic::Gaps m_gaps;
    bool m_lineOn = true;
    int m_layout = 0;
    QVector<Uid> m_selected;
    Hit m_grab;
    QPointF m_pressStage, m_pressView, m_now;
    bool m_down = false, m_dragged = false, m_straight = false, m_styling = false;
};

} // namespace wp
