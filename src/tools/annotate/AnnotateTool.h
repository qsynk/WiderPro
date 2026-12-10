#pragma once

#include "tools/Tool.h"
#include "tools/ToolSupport.h"

#include <QPointF>
#include <QVector>

namespace wp {

// Annotation tool: freehand notes, arrows, arcs (paths of action), spacing
// charts and text notes. Everything goes into the layer's Notes sub-layer
// (created on demand), which never renders in exports.
class AnnotateTool : public Tool {
    Q_OBJECT

public:
    enum Mode {
        Freehand = 0,
        Arrow = 1,
        Arc = 2,
        Spacing = 3,
        Text = 4,
    };
    struct Settings {
        int mode = Freehand;
        double size = 2.5; // Line width, stage units
        bool useCurrentColour = false; // Else the red note pen
        int inbetweens = 3; // Spacing chart
        int ease = 0; // Spacing chart: 0 linear, 1 slow in, 2 slow out, 3 both
        double textSize = 28.0; // Stage units
    };

    QString id() const override { return QStringLiteral("annotate"); }
    QString name() const override { return tr("Annotate"); }
    Category category() const override { return Category::Utilities; }
    int order() const override { return 60; }
    QString description() const override
    {
        return tr("Draw notes, arrows, arcs, spacing charts and text on the Notes layer "
                  "(never rendered).");
    }
    double brushCursorSize() const override
    {
        return m_settings.mode == Freehand ? m_settings.size : 0.0;
    }

    void deactivate() override;
    void press(const ToolEvent &e) override;
    void move(const ToolEvent &e) override;
    void release(const ToolEvent &e) override;
    void cancel() override;
    void paintOverlay(QPainter &p, const CanvasView &view) override;
    QWidget *createOptionsWidget(QWidget *parent) override;
    QWidget *createOptionsBar(QWidget *parent) override;
    void saveSettings(QSettings &s) const override;
    void loadSettings(QSettings &s) override;

    Settings &settings() { return m_settings; }

    // Complete undoable edits in stage coordinates (also used by tests).
    bool addFreehand(const QVector<QPointF> &stage);
    bool addArrow(const QPointF &a, const QPointF &b);
    bool addArc(const QVector<QPointF> &stage);
    bool addSpacingChart(const QPointF &a, const QPointF &b);
    bool addText(const QPointF &stagePos, const QString &text);

private:
    // Makes the Notes sub-layer of the current layer the edited one.
    bool prepare();
    ColorId noteColour() const;
    bool commitItems(const QVector<VectorStroke> &stageStrokes, const QVector<FillRegion> &stageFills,
        const QString &text);
    QVector<VectorStroke> previewStrokes() const;
    double headSize() const { return std::max(10.0, m_settings.size * 5.0); }

    Settings m_settings;
    DrawingEdit m_edit;
    QVector<QPointF> m_points; // Stage
    QPointF m_start, m_end;
    bool m_active = false;
    Uid m_previousSub = 0;
    Uid m_notesSub = 0;
    Uid m_notesLayer = 0;
};

} // namespace wp
