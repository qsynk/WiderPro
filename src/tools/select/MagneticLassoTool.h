#pragma once

#include "tools/SelectionOps.h"
#include "tools/Tool.h"

#include <QImage>
#include <QPolygonF>
#include <QVector>

namespace wp {

// A lasso that keeps to the edges of what is seen. Trace round a shape and let
// go, or click, move and click to set points by hand; the path between them
// follows the edge. It writes the selection area (Document::selection).
class MagneticLassoTool : public Tool {
    Q_OBJECT

public:
    struct Settings {
        double reach = 12; // How far an edge pulls, in screen pixels
        selops::Refer refer = selops::Refer::AllVisible;
        bool antialias = true;
    };

    QString id() const override { return QStringLiteral("magneticlasso"); }
    QString name() const override { return tr("Magnetic Lasso"); }
    Category category() const override { return Category::Selection; }
    int order() const override { return 25; }
    QString description() const override
    {
        return tr("Trace round a shape; the selection keeps to its edge. Shift adds, Alt "
                  "subtracts.");
    }

    void press(const ToolEvent &e) override;
    void move(const ToolEvent &e) override;
    void hover(const ToolEvent &e) override;
    void release(const ToolEvent &e) override;
    void doubleClick(const ToolEvent &e) override;
    bool keyPress(QKeyEvent *e) override;
    bool wantsKey(const QKeyEvent *e) const override;
    void cancel() override;
    void deactivate() override { cancel(); }
    void paintOverlay(QPainter &p, const CanvasView &view) override;
    QWidget *createOptionsWidget(QWidget *parent) override;
    void saveSettings(QSettings &s) const override;
    void loadSettings(QSettings &s) override;

    Settings &settings() { return m_settings; }
    bool isTracing() const { return !m_fixed.isEmpty(); }
    // The outline as it stands, in stage coordinates.
    QPolygonF outline() const { return m_fixed + m_live; }

private:
    void start(const ToolEvent &e);
    void follow(const QPointF &stage);
    void fix(); // Keeps the live piece
    void finish();
    QPoint pixelOf(const QPointF &stage) const;
    QPointF stageOf(const QPoint &pixel) const;
    double viewScale() const;

    Settings m_settings;
    QImage m_image; // What is traced, one pixel per stage unit
    QPointF m_origin;
    QPolygonF m_fixed, m_live;
    QVector<int> m_marks; // Sizes of m_fixed at the points set, for Backspace
    SelectionMask::Op m_op = SelectionMask::Op::Replace;
    QPointF m_pressView;
    bool m_down = false;
    bool m_dragged = false;
    bool m_first = false; // This press began the outline
};

} // namespace wp
