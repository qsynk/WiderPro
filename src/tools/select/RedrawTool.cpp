#include "canvas/CanvasView.h"
#include "geom/StrokeGeometry.h"
#include "geom/VectorLines.h"
#include "tools/Tool.h"
#include "tools/ToolRegistry.h"
#include "tools/ToolSupport.h"
#include "tools/drawing/BarSupport.h"
#include "tools/select/SelectionSupport.h"
#include "widgets/OptionsForm.h"

#include <QLineF>
#include <QPainter>
#include <QSettings>
#include <QTimer>

#include <algorithm>
#include <cmath>

namespace wp {

class RedrawTool final : public Tool {
    Q_OBJECT
public:
    RedrawTool()
    {
        m_notify.setSingleShot(true);
        m_notify.setInterval(250);
        connect(&m_notify, &QTimer::timeout, this, &Tool::optionsChanged);
    }
    QString id() const override { return QStringLiteral("redraw"); }
    QString name() const override { return tr("Redraw Vector Line"); }
    Category category() const override { return Category::Selection; }
    int order() const override { return 47; }
    QString description() const override
    {
        return tr("Trace between two points on an open vector line to replace that section. Width "
                  "mode follows pressure.");
    }

    void press(const ToolEvent &e) override
    {
        cancel();
        auto *doc = document();
        if (!doc || e.button != Qt::LeftButton)
            return;
        if (!doc->currentDrawing() || !doc->canEditCurrentLayer() || doc->editingMask()
            || sel::currentArtMode(doc) != ArtMode::Vector) {
            showMessage(tr("Select an unlocked vector drawing."));
            return;
        }
        const auto &art = sel::currentArt(doc, *doc->currentDrawing());
        m_toStage = sel::currentLocalToStage(doc);
        if (!m_toStage.isInvertible())
            return;
        m_toLocal = m_toStage.inverted();
        const auto pos = m_toLocal.map(e.stagePos);
        const double scale = std::max(1.e-6,
            std::sqrt(std::abs(m_toStage.determinant())) * (canvas() ? canvas()->viewScale() : 1.));
        double best = 8 / scale;
        for (int i = int(art.strokes.size()) - 1; i >= 0; --i) {
            const auto &s = art.strokes[i];
            if (s.type == StrokeType::Invisible || s.closed || s.points.size() < 2)
                continue;
            const double d = std::max(0., geom::distanceToStroke(s, pos) - s.width * .5);
            if (d < best) {
                best = d;
                m_index = i;
            }
        }
        if (m_index < 0) {
            showMessage(tr("Start on an open vector line."));
            return;
        }
        m_layer = doc->currentLayerUid();
        m_frame = doc->currentFrame();
        m_sub = doc->currentSubLayer();
        m_art = doc->currentArtLayer();
        m_serial = doc->editSerial();
        m_original = art.strokes.at(m_index);
        move(e);
    }
    void move(const ToolEvent &e) override
    {
        if (m_index < 0)
            return;
        const auto point = m_toLocal.map(e.stagePos);
        if (!m_trace.isEmpty() && point == m_trace.last().pos)
            return;
        const auto pressure = e.pressure > 0 ? e.pressure : 1.f;
        m_trace.append(
            { point, m_widthOnly ? float(pressure * m_fraction) : pressure, e.tiltX, e.tiltY });
        requestRepaint();
    }
    void release(const ToolEvent &e) override
    {
        auto *doc = document();
        if (m_index < 0)
            return;
        move(e);
        if (!doc || doc->currentLayerUid() != m_layer || doc->currentFrame() != m_frame
            || doc->currentSubLayer() != m_sub || doc->currentArtLayer() != m_art
            || doc->editSerial() != m_serial || doc->editingMask()) {
            cancel();
            return;
        }
        VectorStroke result = m_original;
        if (!geom::redrawLine(result, m_trace, m_widthOnly)) {
            cancel();
            return;
        }
        const int index = m_index;
        cancel();
        DrawingEdit edit(doc);
        QString error;
        if (!edit.begin(&error, false)) {
            showMessage(error);
            return;
        }
        auto &strokes = edit.art().strokes;
        if (index >= strokes.size() || strokes[index].uid != result.uid) {
            edit.cancel();
            return;
        }
        strokes[index] = std::move(result);
        edit.commit(m_widthOnly ? tr("Redraw Line Width") : name());
    }
    void cancel() override
    {
        m_index = -1;
        m_trace.clear();
        m_original = { };
        requestRepaint();
    }
    void paintOverlay(QPainter &p, const CanvasView &view) override
    {
        if (m_index < 0)
            return;
        p.setRenderHint(QPainter::Antialiasing);
        p.setTransform(m_toStage * view.stageToView());
        VectorStroke preview = m_original;
        if (geom::redrawLine(preview, m_trace, m_widthOnly))
            p.fillPath(geom::strokeOutline(preview), QColor(42, 161, 250, 185));
        p.setPen(QPen(QColor(245, 147, 36), 0, Qt::DashLine));
        p.drawPath(geom::centerlinePath(m_trace));
    }
    QWidget *createOptionsWidget(QWidget *parent) override
    {
        auto *f = new OptionsForm(parent);
        f->addSection(name());
        f->addCombo(tr("Mode"), modes(), int(m_widthOnly), [this](int i) { mode(i); });
        f->addSlider(
            tr("Width"), 1, 100, m_fraction * 100, 0, [this](double v) { width(v); }, tr("%"));
        f->addNote(description());
        f->addStretch();
        return f;
    }
    QWidget *createOptionsBar(QWidget *parent) override
    {
        QHBoxLayout *layout = nullptr;
        auto *w = bar::row(parent, &layout);
        layout->addWidget(makeBarCombo(
            tr("Mode"), modes(), int(m_widthOnly), [this](int i) { mode(i); }, nullptr, w));
        auto *size = new BarSlider(tr("Width"), 1, 100, m_fraction * 100, 0, tr("%"), 1, w);
        size->setEnabled(m_widthOnly);
        connect(size, &BarSlider::valueChanged, this, &RedrawTool::width);
        layout->addWidget(size);
        return w;
    }
    void loadSettings(QSettings &s) override
    {
        m_widthOnly = s.value("widthOnly", false).toBool();
        m_fraction = std::clamp(s.value("fraction", .5).toDouble(), .01, 1.);
    }
    void saveSettings(QSettings &s) const override
    {
        s.setValue("widthOnly", m_widthOnly);
        s.setValue("fraction", m_fraction);
    }

private:
    QStringList modes() const { return { tr("Redraw line"), tr("Redraw width") }; }
    void mode(int i)
    {
        m_widthOnly = i != 0;
        m_notify.start();
    }
    void width(double value)
    {
        m_fraction = std::clamp(value * .01, .01, 1.);
        m_notify.start();
    }
    bool m_widthOnly = false;
    double m_fraction = .5;
    QTimer m_notify;
    Uid m_layer = 0, m_sub = 0;
    int m_index = -1, m_frame = 0;
    ArtLayer m_art = ArtLayer::Line;
    quint64 m_serial = 0;
    VectorStroke m_original;
    QVector<StrokePoint> m_trace;
    QTransform m_toStage, m_toLocal;
};

WP_REGISTER_TOOL(RedrawTool)
} // namespace wp
#include "RedrawTool.moc"
