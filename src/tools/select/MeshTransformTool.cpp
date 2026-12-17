#include "tools/select/MeshTransformTool.h"

#include "app/Theme.h"
#include "canvas/CanvasView.h"
#include "tools/MeshWarpOps.h"
#include "tools/ToolRegistry.h"
#include "tools/drawing/BarSupport.h"
#include "tools/select/SelectionSupport.h"
#include "widgets/OptionsForm.h"

#include <QKeyEvent>
#include <QLineF>
#include <QPainter>

#include <algorithm>
#include <cmath>

namespace wp {

WP_REGISTER_TOOL(MeshTransformTool)

namespace {
constexpr double kHitPx = 10.0;
constexpr int kPreviewTargetPx = 800;
}

void MeshTransformTool::activate()
{
    if (!document())
        return;
    if (!m_connected) {
        m_connected = true;
        Document *d = document();
        auto changed = [this]() {
            if (m_editing) {
                cancel();
            }
            refreshGrid();
        };
        connect(d, &Document::currentFrameChanged, this, changed);
        connect(d, &Document::currentLayerChanged, this, changed);
        connect(d, &Document::currentArtLayerChanged, this, changed);
        connect(d, &Document::currentSubLayerChanged, this, changed);
        connect(d, &Document::selectionChanged, this, [this]() {
            if (!m_editing)
                refreshGrid();
        });
        connect(d, &Document::documentReset, this, [this]() {
            m_editing = false;
            m_edit.abandon();
            refreshGrid();
        });
        connect(d, &Document::drawingChanged, this, [this]() {
            if (!m_editing)
                refreshGrid();
        });
    }
    refreshGrid();
}

void MeshTransformTool::deactivate()
{
    cancel();
    if (m_connected && document())
        document()->disconnect(this);
    m_connected = false;
}

void MeshTransformTool::refreshGrid()
{
    m_grid = {};
    if (!document()) {
        requestRepaint();
        return;
    }
    m_localToStage = sel::currentLocalToStage(document());
    const QRectF r = meshwarp::defaultRect(*document());
    if (!r.isNull())
        m_grid = geom::MeshGrid::regular(r, m_cols, m_rows);
    requestRepaint();
}

void MeshTransformTool::setGridSize(int cols, int rows)
{
    cols = std::clamp(cols, 1, 32);
    rows = std::clamp(rows, 1, 32);
    if (cols == m_cols && rows == m_rows)
        return;
    m_cols = cols;
    m_rows = rows;
    if (m_editing)
        cancel();
    refreshGrid();
    emit optionsChanged();
}

void MeshTransformTool::setBicubic(bool on)
{
    m_sampling = on ? geom::Sampling::Bicubic : geom::Sampling::Bilinear;
    emit optionsChanged();
}

int MeshTransformTool::pointAt(const QPointF &viewPos, const QPointF &stagePos) const
{
    if (!m_grid.isValid())
        return -1;
    const QTransform s2v = canvas() ? canvas()->stageToView() : QTransform();
    int best = -1;
    double bestDist = kHitPx;
    for (int i = 0; i < m_grid.points.size(); ++i) {
        const QPointF st = toStage(m_grid.points[i]);
        const double d = canvas() ? QLineF(s2v.map(st), viewPos).length() : QLineF(st, stagePos).length();
        if (d <= bestDist) {
            bestDist = d;
            best = i;
        }
    }
    return best;
}

bool MeshTransformTool::beginEditing()
{
    m_edit.setDocument(document());
    QString err;
    if (!m_edit.begin(&err, false)) {
        showMessage(err);
        return false;
    }
    if (!m_edit.drawing() || m_edit.isMaskEdit()) {
        m_edit.cancel();
        showMessage(tr("There is no art to warp here."));
        return false;
    }
    m_origArt = m_edit.art();
    m_localToStage = m_edit.localToStage();
    m_editing = true;
    return true;
}

void MeshTransformTool::press(const ToolEvent &e)
{
    if (e.button != Qt::LeftButton || !document())
        return;
    if (!m_grid.isValid())
        refreshGrid();
    if (!m_grid.isValid()) {
        showMessage(tr("There is no art to warp."));
        return;
    }
    const int idx = pointAt(e.viewPos, e.stagePos);
    if (idx < 0)
        return;
    if (!m_editing && !beginEditing())
        return;
    m_point = idx;
}

void MeshTransformTool::preview()
{
    if (!m_editing)
        return;
    int factor = 1;
    if (!m_origArt.bitmap.isNull())
        factor = std::max(1, int(std::ceil(double(std::max(m_origArt.bitmap.image.width(),
                                                m_origArt.bitmap.image.height()))
            / kPreviewTargetPx)));
    meshwarp::apply(m_edit, m_origArt, m_grid, m_sampling, factor);
    requestRepaint();
}

void MeshTransformTool::move(const ToolEvent &e)
{
    if (m_point < 0 || !m_editing)
        return;
    m_grid.points[m_point] = m_edit.toLocal(e.stagePos);
    preview();
}

void MeshTransformTool::release(const ToolEvent &e)
{
    if (m_point < 0)
        return;
    if (m_editing)
        m_grid.points[m_point] = m_edit.toLocal(e.stagePos);
    m_point = -1;
    preview();
}

void MeshTransformTool::doubleClick(const ToolEvent &)
{
    if (m_editing)
        commit();
}

bool MeshTransformTool::wantsKey(const QKeyEvent *e) const
{
    return m_editing && (e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter);
}

bool MeshTransformTool::keyPress(QKeyEvent *e)
{
    if (m_editing && (e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter)) {
        commit();
        return true;
    }
    return false;
}

bool MeshTransformTool::commit()
{
    if (!m_editing)
        return false;
    m_editing = false;
    m_point = -1;
    const bool identity = m_grid.isIdentity();
    if (identity || !meshwarp::apply(m_edit, m_origArt, m_grid, m_sampling, 1)) {
        m_edit.cancel();
        refreshGrid();
        if (!identity)
            showMessage(tr("The warped art would be too large; move the points less far."));
        return false;
    }
    m_edit.commit(tr("Mesh Transformation"));
    refreshGrid();
    return true;
}

void MeshTransformTool::reset()
{
    if (m_editing)
        cancel();
    refreshGrid();
}

void MeshTransformTool::cancel()
{
    m_point = -1;
    if (m_editing) {
        m_editing = false;
        m_edit.cancel();
        refreshGrid();
    }
    requestRepaint();
}

void MeshTransformTool::paintOverlay(QPainter &p, const CanvasView &view)
{
    if (!m_grid.isValid())
        return;
    const ThemeColors &c = Theme::colors();
    const QTransform s2v = view.stageToView();
    auto vp = [&](int col, int row) { return s2v.map(toStage(m_grid.at(col, row))); };
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    QPen line(c.accent, 1.2);
    line.setCosmetic(true);
    p.setPen(line);
    p.setBrush(Qt::NoBrush);
    for (int r = 0; r <= m_grid.rows; ++r)
        for (int col = 0; col < m_grid.cols; ++col)
            p.drawLine(vp(col, r), vp(col + 1, r));
    for (int col = 0; col <= m_grid.cols; ++col)
        for (int r = 0; r < m_grid.rows; ++r)
            p.drawLine(vp(col, r), vp(col, r + 1));
    p.setBrush(c.panel);
    for (int r = 0; r <= m_grid.rows; ++r)
        for (int col = 0; col <= m_grid.cols; ++col)
            p.drawEllipse(vp(col, r), 4.0, 4.0);
    p.restore();
}

QWidget *MeshTransformTool::createOptionsBar(QWidget *parent)
{
    QHBoxLayout *h = nullptr;
    QWidget *w = bar::row(parent, &h);
    auto *cols = new BarSlider(tr("Columns"), 1, 16, m_cols, 0, QString(), 1.0, w);
    connect(cols, &BarSlider::valueChanged, this, [this](double v) { setGridSize(int(v), m_rows); });
    h->addWidget(cols);
    auto *rows = new BarSlider(tr("Rows"), 1, 16, m_rows, 0, QString(), 1.0, w);
    connect(rows, &BarSlider::valueChanged, this, [this](double v) { setGridSize(m_cols, int(v)); });
    h->addWidget(rows);
    return w;
}

QWidget *MeshTransformTool::createOptionsWidget(QWidget *parent)
{
    auto *f = new OptionsForm(parent);
    f->addSection(tr("Mesh Transformation"));
    f->addSlider(tr("Columns"), 1, 16, m_cols, 0, [this](double v) { setGridSize(int(v), m_rows); });
    f->addSlider(tr("Rows"), 1, 16, m_rows, 0, [this](double v) { setGridSize(m_cols, int(v)); });
    f->addCheck(tr("Bicubic resampling"), bicubic(), [this](bool v) { setBicubic(v); },
        tr("Smoother bitmap warps (slightly slower) instead of bilinear."));
    f->addButtonRow(tr("Mesh"), { tr("Apply"), tr("Reset") }, -1, [this](int i) {
        if (i == 0)
            commit();
        else
            reset();
    });
    f->addNote(tr("The grid covers the selection, or the whole art of the current drawing. Drag "
                  "its points; Enter applies, Esc cancels. Bitmaps follow the selection."));
    f->addStretch();
    return f;
}

void MeshTransformTool::saveSettings(QSettings &s) const
{
    s.setValue("cols", m_cols);
    s.setValue("rows", m_rows);
    s.setValue("bicubic", bicubic());
}

void MeshTransformTool::loadSettings(QSettings &s)
{
    m_cols = std::clamp(s.value("cols", m_cols).toInt(), 1, 32);
    m_rows = std::clamp(s.value("rows", m_rows).toInt(), 1, 32);
    m_sampling = s.value("bicubic", false).toBool() ? geom::Sampling::Bicubic : geom::Sampling::Bilinear;
}

} // namespace wp
