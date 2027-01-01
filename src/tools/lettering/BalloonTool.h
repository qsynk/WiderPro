#pragma once

#include "lettering/Styles.h"
#include "tools/Tool.h"
#include "tools/lettering/LiveEdit.h"

#include <QPointer>
#include <QTimer>

#include <optional>

namespace wp {

class TextBox;

// Drag to make a speech balloon and type. Click one to change it: handles for
// its size and its tail, a double click for its words.
class BalloonTool : public Tool {
    Q_OBJECT

public:
    BalloonTool();
    ~BalloonTool() override;

    QString id() const override { return QStringLiteral("balloon"); }
    QString name() const override { return tr("Balloon"); }
    Category category() const override { return Category::Drawing; }
    int order() const override { return 51; }
    QKeySequence defaultShortcut() const override { return QKeySequence(QStringLiteral("Alt+8")); }
    QString description() const override
    {
        return tr("Drag to make a speech balloon and type. Double click changes its words.");
    }

    void activate() override;
    void deactivate() override;
    void press(const ToolEvent &e) override;
    void move(const ToolEvent &e) override;
    void release(const ToolEvent &e) override;
    void doubleClick(const ToolEvent &e) override;
    bool keyPress(QKeyEvent *e) override;
    bool wantsKey(const QKeyEvent *e) const override;
    void cancel() override;
    bool handleEditAction(EditAction action) override;
    void paintOverlay(QPainter &p, const CanvasView &view) override;
    QWidget *createOptionsWidget(QWidget *parent) override;
    void saveSettings(QSettings &s) const override;
    void loadSettings(QSettings &s) override;

    // The chosen balloon ("" when none) and how new ones look.
    QString selected() const { return m_selected.id; }
    std::optional<lettering::Balloon> selectedBalloon(QTransform *placement = nullptr) const;
    lettering::Balloon &look() { return m_look; }
    // Applies the look to the chosen balloon, as the options do.
    void lookChanged(bool more = false);
    void useStyle(const lettering::NamedStyle &style);

private:
    struct Selected : LiveEdit::Place {
        QString id;
    };
    enum class Grab { None, New, Move, Resize, Tip, Bend };
    struct Handle {
        Grab grab = Grab::None;
        int tail = 0;
        int x = 0, y = 0; // Which edges of the box a resize moves
        QPointF at; // Stage
    };

    QVector<Handle> handles() const;
    Handle handleAt(const QPointF &viewPos) const;
    // The balloon under the pointer, on this or another layer.
    Selected find(const QPointF &stagePos) const;
    QTransform toStage(const Selected &s) const;
    bool usable() const; // The chosen one is still on screen
    void select(const Selected &s);
    void deselect();
    void create(const QRectF &stageBox);
    void editText();
    void finishText(bool keep);
    void endSlider();
    void modify(const QString &text,
        const std::function<void(ArtContent &, lettering::Balloon &, QTransform &)> &change);
    void drag(const ToolEvent &e);
    void report(const lettering::Made &made);
    QRectF viewBounds() const;

    lettering::Balloon m_look;
    QString m_style = QStringLiteral("speech");
    Selected m_selected;
    LiveEdit m_live;
    QPointer<TextBox> m_box;
    QTimer m_slider; // Commits a slider change that never said it was done
    Handle m_grab;
    QPointF m_pressStage, m_pressView, m_nowStage;
    bool m_dragged = false, m_copy = false, m_hint = false, m_again = false;
    qint64 m_tapped = 0;
};

} // namespace wp
