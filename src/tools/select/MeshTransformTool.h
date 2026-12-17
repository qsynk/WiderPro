#pragma once

#include "geom/MeshWarp.h"
#include "tools/Tool.h"
#include "tools/ToolSupport.h"

namespace wp {

// Mesh Transformation (G14): an N x M grid over the selection (or the whole
// art of the current drawing). Drag grid points to warp bitmap art
// (resampled) and vector art (stroke points and fill paths mapped through the
// same mesh). Enter commits as one undo step; Esc cancels.
class MeshTransformTool : public Tool {
    Q_OBJECT

public:
    QString id() const override { return QStringLiteral("mesh-transform"); }
    QString name() const override { return tr("Mesh Transformation"); }
    Category category() const override { return Category::Selection; }
    int order() const override { return 45; }
    QString description() const override
    {
        return tr("Drag the points of a grid to warp the art. Enter applies, Esc cancels.");
    }
    QCursor cursor() const override { return Qt::ArrowCursor; }

    void activate() override;
    void deactivate() override;
    void press(const ToolEvent &e) override;
    void move(const ToolEvent &e) override;
    void release(const ToolEvent &e) override;
    void doubleClick(const ToolEvent &e) override;
    bool keyPress(QKeyEvent *e) override;
    bool wantsKey(const QKeyEvent *e) const override;
    void cancel() override;
    void paintOverlay(QPainter &p, const CanvasView &view) override;
    QWidget *createOptionsWidget(QWidget *parent) override;
    QWidget *createOptionsBar(QWidget *parent) override;
    void saveSettings(QSettings &s) const override;
    void loadSettings(QSettings &s) override;

    int columns() const { return m_cols; }
    int rowCount() const { return m_rows; }
    void setGridSize(int cols, int rows);
    bool bicubic() const { return m_sampling == geom::Sampling::Bicubic; }
    void setBicubic(bool on);
    bool isEditing() const { return m_editing; }
    // The mesh in the local coordinates of the edited art.
    const geom::MeshGrid &grid() const { return m_grid; }
    void refreshGrid();
    // Applies the warp (full quality) as one undo step. False when nothing changed.
    bool commit();
    void reset();

private:
    int pointAt(const QPointF &viewPos, const QPointF &stagePos) const;
    bool beginEditing();
    void preview();
    QPointF toStage(const QPointF &local) const { return m_edit.isActive() ? m_edit.localToStage().map(local) : m_localToStage.map(local); }

    int m_cols = 4;
    int m_rows = 4;
    geom::Sampling m_sampling = geom::Sampling::Bilinear;
    geom::MeshGrid m_grid;
    ArtContent m_origArt;
    DrawingEdit m_edit;
    QTransform m_localToStage;
    int m_point = -1;
    bool m_editing = false;
    bool m_connected = false;
};

} // namespace wp
