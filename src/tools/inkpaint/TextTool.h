#pragma once

#include "lettering/Typeset.h"
#include "tools/Tool.h"
#include "tools/lettering/LiveEdit.h"

#include <QColor>
#include <QFont>
#include <QPainterPath>
#include <QPointer>

class QPlainTextEdit;

namespace wp {

class TextBox;

// Click on the canvas to type; Ctrl+Enter (or clicking elsewhere) commits the
// text as a filled shape in the current colour, Esc cancels. A click on text
// changes it where it stands: drag moves it, the round handle sets the width
// its lines wrap at.
class TextTool : public Tool {
    Q_OBJECT

public:
    struct Settings {
        QString family;
        double size = 48.0; // Stage units (pixels at 100%)
        bool bold = false;
        bool italic = false;
        int align = 0; // 0 left, 1 centre, 2 right
        double lineSpacing = 1.0;
        bool editable = true;
        bool vertical = false;
        bool ruby = false;
        bool combineDigits = true;
        double tracking = 0; // Percent of the size
        bool upper = false;
        double edge = 0; // Outline around the letters, pixels
        QColor edgeColour = Qt::white;
        QString features; // See lettering::TextStyle
        QString curve, shape; // Of the text that is being written or changed
        bool follow = false; // A click on a line writes along it, inside one fills it

        lettering::TextStyle style() const;
    };

    TextTool();
    ~TextTool() override;

    QString id() const override { return QStringLiteral("text"); }
    QString name() const override { return tr("Text"); }
    Category category() const override { return Category::Drawing; }
    int order() const override { return 50; }
    QKeySequence defaultShortcut() const override { return QKeySequence(QStringLiteral("Alt+9")); }
    QString description() const override
    {
        return tr("Click text to edit or an empty area to type. Ctrl+Enter applies, Esc cancels.");
    }
    QCursor cursor() const override { return Qt::IBeamCursor; }

    void activate() override;
    void deactivate() override;
    void press(const ToolEvent &e) override;
    void move(const ToolEvent &e) override;
    void release(const ToolEvent &e) override;
    bool keyPress(QKeyEvent *e) override;
    void cancel() override;
    void paintOverlay(QPainter &p, const CanvasView &view) override;
    QWidget *createOptionsWidget(QWidget *parent) override;
    void saveSettings(QSettings &s) const override;
    void loadSettings(QSettings &s) override;

    Settings &settings() { return m_settings; }

    // Outline of `text` laid out with the current settings, top-left at the origin.
    QPainterPath layoutText(const QString &text) const;
    // Adds `text` at `stagePos` to the current drawing (fill path, or pixels on bitmap art).
    bool commitText(const QString &text, const QPointF &stagePos);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    enum class Drag { None, Text, Width };

    void openEditor(const QPointF &viewPos, const QPointF &stagePos);
    void commitEditor();
    void closeEditor();
    void styleEditor();
    QFont font(double pixelSize) const;
    // The regions of a new text whose origin `placement` puts into the drawing.
    QVector<FillRegion> regions(const QString &text, const QTransform &placement, ColorId colour,
        bool editable) const;
    // Text that is there already.
    bool editExisting(const ToolEvent &e);
    void apply(); // Shows the words and settings as they are now
    void finishEditing(bool keep);
    QRectF editedBox() const; // Stage
    QPointF widthHandle() const; // Stage
    bool onWidthHandle(const QPointF &viewPos) const;

    Settings m_settings;
    QPointer<QPlainTextEdit> m_editor;
    QPointF m_anchorStage;
    LiveEdit m_live;
    QPointer<TextBox> m_box; // While text that is there is being changed
    QString m_item; // Its id (lettering::Words)
    double m_width = 0; // Where its lines wrap; 0: where the words do
    QPointF m_offset; // How far it has been dragged, drawing coordinates
    Drag m_drag = Drag::None;
    QPointF m_pressStage, m_pressView, m_offsetAtPress;
    bool m_dragged = false;
    // Where the open editor's text goes, whatever is current when it is committed.
    struct Target {
        Uid layer = 0;
        Uid subLayer = 0;
        int frame = 0;
        QString drawing; // Empty for an empty cell
    };
    Target m_target;
    bool writeAtTarget(const QString &text, const QPointF &stagePos, const Target &at);
    bool writeText(const QString &text, const QPointF &stagePos);
    // Sets curve or shape from the line at a place of the current drawing.
    void followLineAt(const QPointF &stagePos);
};

} // namespace wp
