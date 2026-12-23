#pragma once

#include "tools/Tool.h"

#include <QFont>
#include <QPainterPath>
#include <QPointer>

class QPlainTextEdit;

namespace wp {

// Click on the canvas to type; Ctrl+Enter (or clicking elsewhere) commits the
// text as a filled shape in the current colour, Esc cancels.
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
    };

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
    void openEditor(const QPointF &viewPos, const QPointF &stagePos);
    void commitEditor();
    void closeEditor();
    void styleEditor();
    QFont font(double pixelSize) const;

    Settings m_settings;
    QPointer<QPlainTextEdit> m_editor;
    QPointF m_anchorStage;
    Uid m_editFill = 0;
    // Where the open editor's text goes, whatever is current when it is committed.
    struct Target {
        Uid layer = 0;
        Uid subLayer = 0;
        int frame = 0;
        QString drawing; // Empty for an empty cell
    };
    Target m_target;
    bool writeAtTarget(const QString &text, const QPointF &stagePos, Uid fill, const Target &at);
    bool writeText(const QString &text, const QPointF &stagePos, Uid target);
};

} // namespace wp
