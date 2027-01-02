#pragma once

#include "tools/Tool.h"
#include "geom/Snapping.h"
#include "tools/ToolSupport.h"
#include "tools/select/BoxGizmo.h"
#include "tools/select/SelectionSupport.h"

#include <QImage>
#include <QPainterPath>
#include <QPolygonF>

namespace wp {

// Selects, moves, scales, rotates and skews vector strokes/fills (or a pixel
// region of bitmap art) with a transform box.
class SelectTool : public Tool {
    Q_OBJECT

public:
    struct Settings {
        bool lasso = false;
        bool allArtLayers = false;
        bool permanent = false;
    };

    explicit SelectTool(QObject *parent = nullptr);
    ~SelectTool() override;

    QString id() const override { return QStringLiteral("select"); }
    QString name() const override { return tr("Select"); }
    Category category() const override { return Category::Selection; }
    int order() const override { return 10; }
    QKeySequence defaultShortcut() const override { return QKeySequence(QStringLiteral("Alt+S")); }
    QString description() const override
    {
        return tr("Select and transform art. Drag a marquee (hold Alt for a lasso); Shift adds, "
                  "Ctrl toggles.");
    }
    QCursor cursor() const override { return Qt::ArrowCursor; }

    void activate() override;
    void deactivate() override;
    void press(const ToolEvent &e) override;
    void move(const ToolEvent &e) override;
    void release(const ToolEvent &e) override;
    void hover(const ToolEvent &e) override;
    bool keyPress(QKeyEvent *e) override;
    bool wantsKey(const QKeyEvent *e) const override;
    void cancel() override;
    void paintOverlay(QPainter &p, const CanvasView &view) override;
    QWidget *createOptionsWidget(QWidget *parent) override;
    QWidget *createOptionsBar(QWidget *parent) override;
    bool handleEditAction(EditAction action) override;
    void saveSettings(QSettings &s) const override;
    void loadSettings(QSettings &s) override;

    // --- Programmatic API (also used by the options panel and tests) -------------
    Settings &settings() { return m_settings; }
    const sel::ItemSet &selection() const { return m_sel; }
    bool hasSelection() const;
    bool hasFloating() const { return m_floating; }
    bool hasBitmapRegion() const { return m_hasRegion; }
    // Axis-aligned bounds of the selection in stage coordinates (empty if nothing selected).
    QRectF selectionBounds() const;
    void clearSelection();
    void selectAll();
    // Selects the items touched by `stageArea` on the current drawing.
    void selectInArea(const QPainterPath &stageArea, Qt::KeyboardModifiers mods = {});
    // Applies a stage-space transform to the selection as one undo step.
    bool applyTransform(const QTransform &stageDelta, const QString &undoText);
    bool flip(bool horizontal);
    bool rotate90(bool clockwise);
    bool deleteSelection();
    bool copySelection();
    bool cutSelection();
    bool paste();
    // Sets the numeric geometry (X/Y = top-left of the selection box in stage units).
    bool setGeometry(double x, double y, double w, double h);
    // Moved selections catch the edges and points around them (a view option).
    void setSnapToObjects(bool on);
    // Bitmap: lifts the region and drops it again.
    void dropFloating();

private:
    enum class Mode {
        Idle,
        Marquee,
        Transform,
        Pivot,
    };

    QTransform localToStage() const;
    bool currentIsBitmap() const;
    QVector<ArtLayer> candidateLayers() const;
    ArtContent &editArt(DrawingEdit &edit, ArtLayer a) const;
    void refreshGizmo(bool resetPivot);
    void onContextChanged();
    void onDrawingChanged(Uid layer, const QString &name);
    void onUndoIndexChanged();

    bool beginTransformDrag(BoxGizmo::Handle handle, const ToolEvent &e);
    void updateTransformDrag(const ToolEvent &e);
    void finishTransformDrag();
    void applyDragDelta(const QTransform &stageDelta);
    // The move with the catch of nearby edges, points and spacings added.
    QTransform snappedMove(const QTransform &move, Qt::KeyboardModifiers mods);

    // Vector selection
    void selectByPath(const QPainterPath &localArea, Qt::KeyboardModifiers mods);
    bool pickAndSelect(const ToolEvent &e);
    QPainterPath marqueeStagePath() const;

    // Bitmap regions
    bool liftRegion(bool clearPixels);
    QImage regionImage(QRectF *localRect) const;
    void commitFloating(const QString &text);
    void startFloatingPaste(const QImage &image);
    bool deleteBitmapRegion();
    QTransform localToPixel(const BitmapCanvas &bc) const;

    Settings m_settings;
    sel::ItemSet m_sel;
    BoxGizmo m_gizmo;
    bool m_pivotCustom = false;
    double m_angle = 0;

    Mode m_mode = Mode::Idle;
    BoxGizmo::Handle m_handle = BoxGizmo::None;
    QPointF m_pressStage;
    QPointF m_pressView;
    QPolygonF m_lasso; // Stage coordinates
    QPointF m_marqueeEnd;
    bool m_useLasso = false;
    Qt::KeyboardModifiers m_pressMods;
    QTransform m_delta; // Stage-space transform of the running drag
    DrawingEdit m_edit;
    Drawing m_orig;
    bool m_dragMoved = false;
    bool m_lifting = false;

    // Snapping while a selection is moved (gathered when the drag starts).
    snapping::Targets m_snapTargets;
    QVector<QPointF> m_snapPoints;
    QRectF m_snapBox;
    snapping::Snap m_snap;

    // Bitmap state (drawing-local coordinates)
    bool m_hasRegion = false;
    QPainterPath m_region;
    bool m_floating = false;
    QImage m_floatImage;
    QRectF m_floatRect;
    QTransform m_floatBase; // Float transform at drag start
    QTransform m_floatXform; // Current local-space transform of the floating pixels
    bool m_committing = false;
    bool m_connected = false;
};

} // namespace wp
