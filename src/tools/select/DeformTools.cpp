#include "canvas/CanvasView.h"
#include "geom/Deform.h"
#include "tools/MeshWarpOps.h"
#include "tools/Tool.h"
#include "tools/ToolRegistry.h"
#include "tools/drawing/BarSupport.h"
#include "tools/select/SelectionSupport.h"
#include "widgets/OptionsForm.h"

#include <QKeyEvent>
#include <QLineF>
#include <QPainter>
#include <QPushButton>
#include <QSettings>
#include <QTimer>

#include <algorithm>
#include <cmath>
#include <utility>

namespace wp {

class LiquifyTool final : public Tool {
    Q_OBJECT
public:
    LiquifyTool()
    {
        m_notify.setSingleShot(true);
        m_notify.setInterval(250);
        connect(&m_notify, &QTimer::timeout, this, &Tool::optionsChanged);
    }
    QString id() const override { return QStringLiteral("liquify"); }
    QString name() const override { return tr("Liquify"); }
    Category category() const override { return Category::Selection; }
    int order() const override { return 50; }
    QString description() const override
    {
        return tr(
            "Drag over bitmap art to reshape it. Alt reverses the effect. Esc cancels the stroke.");
    }
    bool hasBrushSize() const override { return true; }
    double brushSize() const override { return m_size; }
    double brushCursorSize() const override { return m_size; }
    void setBrushSize(double v) override
    {
        m_size = std::clamp(v, 2., 500.);
        m_notify.start();
        requestRepaint();
    }
    void activate() override
    {
        if (document())
            connect(document(), &Document::documentReset, this, &LiquifyTool::abandon,
                Qt::UniqueConnection);
    }
    void deactivate() override
    {
        cancel();
        if (document())
            document()->disconnect(this);
    }
    void press(const ToolEvent &e) override
    {
        if (e.button != Qt::LeftButton || !document())
            return;
        cancel();
        m_edit.setDocument(document());
        QString error;
        if (!m_edit.begin(&error, false)) {
            showMessage(error);
            return;
        }
        if (m_edit.art().bitmap.isNull() || m_edit.artMode() != ArtMode::Bitmap) {
            m_edit.cancel();
            showMessage(tr("Select bitmap artwork to liquify."));
            return;
        }
        m_changed = false;
        m_previous = m_edit.toLocal(e.stagePos);
        if (m_mode != geom::LiquifyMode::Push)
            apply(e, true);
    }
    void move(const ToolEvent &e) override { apply(e, false); }
    void release(const ToolEvent &e) override
    {
        if (!m_edit.isActive())
            return;
        apply(e, false);
        if (m_changed)
            m_edit.commit(name());
        else
            cancel();
    }
    void cancel() override
    {
        if (m_edit.isActive())
            m_edit.cancel();
        m_changed = false;
    }
    QWidget *createOptionsWidget(QWidget *parent) override
    {
        auto *f = new OptionsForm(parent);
        f->addSection(name());
        f->addCombo(tr("Mode"), modes(), int(m_mode), [this](int i) { setMode(i); });
        f->addSlider(
            tr("Size"), 2, 500, m_size, 1, [this](double v) { setBrushSize(v); }, tr(" px"));
        f->addSlider(
            tr("Strength"), 1, 100, m_strength, 0, [this](double v) { setStrength(v); }, tr("%"));
        f->addNote(description());
        f->addStretch();
        return f;
    }
    QWidget *createOptionsBar(QWidget *parent) override
    {
        QHBoxLayout *layout = nullptr;
        auto *w = bar::row(parent, &layout);
        layout->addWidget(makeBarCombo(
            tr("Mode"), modes(), int(m_mode), [this](int i) { setMode(i); }, nullptr, w));
        auto *size = new BarSlider(tr("Size"), 2, 500, m_size, 1, tr(" px"), 2, w);
        connect(size, &BarSlider::valueChanged, this, &LiquifyTool::setBrushSize);
        layout->addWidget(size);
        auto *strength = new BarSlider(tr("Strength"), 1, 100, m_strength, 0, tr("%"), 1, w);
        connect(strength, &BarSlider::valueChanged, this, &LiquifyTool::setStrength);
        layout->addWidget(strength);
        return w;
    }
    void saveSettings(QSettings &s) const override
    {
        s.setValue("mode", int(m_mode));
        s.setValue("size", m_size);
        s.setValue("strength", m_strength);
    }
    void loadSettings(QSettings &s) override
    {
        m_mode = geom::LiquifyMode(std::clamp(s.value("mode", 0).toInt(), 0, 3));
        m_size = std::clamp(s.value("size", 100).toDouble(), 2., 500.);
        m_strength = std::clamp(s.value("strength", 60).toDouble(), 1., 100.);
    }

private:
    void abandon()
    {
        m_edit.abandon();
        m_changed = false;
    }
    void apply(const ToolEvent &e, bool first)
    {
        if (!m_edit.isActive())
            return;
        if (!m_edit.isMaskEdit() && !m_edit.drawing()) {
            abandon();
            return;
        }
        const auto end = m_edit.toLocal(e.stagePos);
        const auto v = end - m_previous;
        if (!first && v.isNull())
            return;
        const double radius = m_size / (2 * std::max(1.e-6, m_edit.stageScale()));
        const double amount = (e.modifiers.testFlag(Qt::AltModifier) ? -1 : 1) * m_strength * .01
            * std::clamp(double(e.pressure), .05, 1.);
        const double length = std::hypot(v.x(), v.y());
        const double spacing = std::max(m_edit.art().bitmap.scale, radius * .25);
        const int steps = int(std::clamp(std::ceil(length / spacing), 1., 256.));
        const auto delta = v / steps;
        // Radial modes use distance, so dense tablet samples do not make
        // the effect stronger than a mouse following the same path.
        const double weight = first || m_mode == geom::LiquifyMode::Push
            ? 1.
            : std::min(1., length / (steps * spacing));
        bool changed = false;
        for (int i = 1; i <= steps; ++i) {
            const auto centre = m_previous + delta * i;
            changed |= geom::liquifyDab(
                m_edit.art().bitmap, centre, delta, radius, amount * weight, m_mode);
        }
        m_previous = end;
        if (changed) {
            m_changed = true;
            m_edit.touch();
        }
    }
    QStringList modes() const { return { tr("Push"), tr("Pinch"), tr("Expand"), tr("Twirl") }; }
    void setMode(int i)
    {
        m_mode = geom::LiquifyMode(std::clamp(i, 0, 3));
        m_notify.start();
    }
    void setStrength(double v)
    {
        m_strength = std::clamp(v, 1., 100.);
        m_notify.start();
    }
    DrawingEdit m_edit;
    QPointF m_previous;
    bool m_changed = false;
    double m_size = 100, m_strength = 60;
    geom::LiquifyMode m_mode = geom::LiquifyMode::Push;
    QTimer m_notify;
};

class PuppetWarpTool final : public Tool {
    Q_OBJECT
public:
    QString id() const override { return QStringLiteral("puppet-warp"); }
    QString name() const override { return tr("Puppet Warp"); }
    Category category() const override { return Category::Selection; }
    int order() const override { return 51; }
    QString description() const override
    {
        return tr("Click to place pins, drag a pin to pose the art, Alt-click to remove. Enter "
                  "applies, Esc cancels.");
    }

    void activate() override
    {
        auto *doc = document();
        if (!doc)
            return;
        connect(doc, &Document::documentReset, this, &PuppetWarpTool::cancel);
        connect(doc, &Document::currentLayerChanged, this, &PuppetWarpTool::cancel);
        connect(doc, &Document::currentFrameChanged, this, &PuppetWarpTool::cancel);
        connect(doc, &Document::currentArtLayerChanged, this, &PuppetWarpTool::cancel);
        connect(doc, &Document::currentSubLayerChanged, this, &PuppetWarpTool::cancel);
        connect(doc, &Document::selectionChanged, this, &PuppetWarpTool::cancel);
        connect(doc, &Document::sceneChanged, this, &PuppetWarpTool::cancel);
    }
    void deactivate() override
    {
        cancel();
        if (document())
            document()->disconnect(this);
    }
    void press(const ToolEvent &e) override
    {
        if (!document() || e.button != Qt::LeftButton)
            return;
        const auto *layer = document()->currentLayer();
        const auto *d = document()->currentDrawing();
        if (!layer || !d || layer->isEffectivelyLocked() || !layer->isEffectivelyVisible()
            || document()->editingMask() || sel::currentArt(document(), *d).isEmpty()) {
            showMessage(tr("Choose an unlocked drawing with visible artwork."));
            return;
        }
        if (m_pins.isEmpty()) {
            m_bounds = meshwarp::defaultRect(*document());
            m_toStage = sel::currentLocalToStage(document());
            if (m_bounds.isEmpty() || !m_toStage.isInvertible())
                return;
        }
        const auto p = m_toStage.inverted().map(e.stagePos);
        const auto view = canvas() ? canvas()->stageToView() : QTransform();
        const auto xf = m_toStage * view;
        double best = 9.;
        int hit = -1;
        for (int i = 0; i < m_pins.size(); ++i) {
            const double dist = QLineF(xf.map(p), xf.map(m_pins.at(i).target)).length();
            if (dist < best) {
                hit = i;
                best = dist;
            }
        }
        m_drag = -1;
        if (e.modifiers.testFlag(Qt::AltModifier)) {
            if (hit >= 0) {
                m_pins.removeAt(hit);
                updateMesh();
            }
            return;
        }
        if (hit < 0) {
            if (m_pins.size() >= 128) {
                showMessage(tr("This pose already has 128 pins."));
                return;
            }
            QVector<geom::Pin> inverse;
            for (const auto &pin : m_pins)
                inverse.append({ pin.target, pin.source });
            const auto source = geom::puppetPoint(p, inverse);
            if (!m_bounds.contains(source)) {
                showMessage(tr("Place pins inside the artwork or selected area."));
                return;
            }
            hit = int(m_pins.size());
            m_pins.append({ source, p });
            updateMesh();
        }
        m_drag = hit;
        m_offset = m_pins.at(hit).target - p;
    }
    void move(const ToolEvent &e) override
    {
        if (m_drag < 0)
            return;
        m_pins[m_drag].target = m_toStage.inverted().map(e.stagePos) + m_offset;
        updateMesh();
    }
    void release(const ToolEvent &e) override
    {
        move(e);
        m_drag = -1;
    }
    void cancel() override
    {
        m_drag = -1;
        m_pins.clear();
        m_grid = { };
        m_preview = { };
        m_curves = { };
        requestRepaint();
    }
    bool wantsKey(const QKeyEvent *e) const override
    {
        return !m_pins.isEmpty() && (e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter);
    }
    bool keyPress(QKeyEvent *e) override
    {
        if (!wantsKey(e))
            return false;
        apply();
        return true;
    }
    void paintOverlay(QPainter &p, const CanvasView &view) override
    {
        if (m_pins.isEmpty())
            return;
        const auto xf = m_toStage * view.stageToView();
        p.setRenderHint(QPainter::Antialiasing);
        if (!m_preview.isNull()) {
            p.save();
            p.setTransform(xf);
            p.setOpacity(.7);
            p.drawImage(m_preview.bounds(), m_preview.image);
            p.restore();
        }
        p.setPen(QPen(QColor(64, 210, 240, 210), 1.6));
        p.drawPath(xf.map(m_curves));
        p.setPen(QPen(QColor(64, 195, 235, 130), 1));
        for (int i = 0; i <= 32; i += 4) {
            QPolygonF row, col;
            for (int j = 0; j <= 32; ++j) {
                row.append(xf.map(m_grid.at(j, i)));
                col.append(xf.map(m_grid.at(i, j)));
            }
            p.drawPolyline(row);
            p.drawPolyline(col);
        }
        for (int i = 0; i < m_pins.size(); ++i) {
            const auto &pin = m_pins.at(i);
            p.setPen(QPen(QColor(255, 183, 98), 1, Qt::DashLine));
            p.drawLine(xf.map(pin.source), xf.map(pin.target));
            p.setPen(QPen(QColor(27, 29, 36), 1.5));
            p.setBrush(i == m_drag ? QColor(255, 183, 98) : Qt::white);
            p.drawEllipse(xf.map(pin.target), 5, 5);
        }
    }
    QWidget *createOptionsBar(QWidget *parent) override
    {
        QHBoxLayout *layout = nullptr;
        auto *w = bar::row(parent, &layout);
        auto *applyButton = new QPushButton(tr("Apply"), w);
        auto *reset = new QPushButton(tr("Reset Pins"), w);
        connect(applyButton, &QPushButton::clicked, this, &PuppetWarpTool::apply);
        connect(reset, &QPushButton::clicked, this, &PuppetWarpTool::cancel);
        layout->addWidget(applyButton);
        layout->addWidget(reset);
        layout->addWidget(new QLabel(tr("Alt-click removes a pin"), w));
        return w;
    }
    QWidget *createOptionsWidget(QWidget *parent) override
    {
        auto *f = new OptionsForm(parent);
        f->addSection(name());
        f->addNote(description());
        f->addNote(tr("Leave pins at joints to keep them still. The preview overlays the original "
                      "drawing until you apply the pose."));
        f->addStretch();
        return f;
    }

private:
    void apply()
    {
        if (!m_grid.isValid() || m_grid.isIdentity()) {
            cancel();
            return;
        }
        const auto grid = m_grid;
        cancel();
        DrawingEdit edit(document());
        QString error;
        if (!edit.begin(&error, false)) {
            showMessage(error);
            return;
        }
        const auto art = edit.art();
        if (edit.isMaskEdit() || !meshwarp::apply(edit, art, grid, geom::Sampling::Bicubic)) {
            edit.cancel();
            showMessage(tr("The pose could not be applied. Check the drawing and pin positions."));
            return;
        }
        edit.commit(name());
    }
    void updateMesh()
    {
        m_grid = geom::puppetGrid(m_bounds, m_pins);
        m_preview = { };
        m_curves = { };
        const auto *d = document()->currentDrawing();
        if (d && !m_grid.isIdentity()) {
            auto art = sel::currentArt(document(), *d);
            auto &b = art.bitmap;
            if (!b.isNull()) {
                const double factor
                    = std::max(1., std::max(b.image.width(), b.image.height()) / 600.);
                if (factor > 1) {
                    b.image
                        = b.image.scaled(600, 600, Qt::KeepAspectRatio, Qt::SmoothTransformation);
                    b.scale *= factor;
                }
                const auto bounds = b.bounds().united(m_grid.warpedBounds());
                if (bounds.width() * bounds.height() / (b.scale * b.scale) < 2000000)
                    geom::warpBitmap(b, m_grid, geom::Sampling::Bilinear, m_preview);
            }
            geom::warpVector(art, m_grid);
            for (const auto &stroke : std::as_const(art.strokes)) {
                if (stroke.points.isEmpty())
                    continue;
                m_curves.moveTo(stroke.points.front().pos);
                for (const auto &point : stroke.points)
                    m_curves.lineTo(point.pos);
            }
            for (const auto &fill : std::as_const(art.fills))
                m_curves.addPath(fill.path);
        }
        requestRepaint();
    }
    int m_drag = -1;
    QPointF m_offset;
    QVector<geom::Pin> m_pins;
    QRectF m_bounds;
    QTransform m_toStage;
    geom::MeshGrid m_grid;
    BitmapCanvas m_preview;
    QPainterPath m_curves;
};

WP_REGISTER_TOOL(LiquifyTool)
WP_REGISTER_TOOL(PuppetWarpTool)
} // namespace wp

#include "DeformTools.moc"
