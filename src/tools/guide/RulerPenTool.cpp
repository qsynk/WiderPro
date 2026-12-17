#include "canvas/CanvasView.h"
#include "core/Document.h"
#include "geom/StrokeGeometry.h"
#include "tools/Tool.h"
#include "tools/ToolRegistry.h"
#include "tools/drawing/BarSupport.h"
#include "widgets/OptionsForm.h"

#include <QLineF>
#include <QPainter>

#include <algorithm>
#include <utility>

namespace wp {
class RulerPenTool final : public Tool {
    Q_OBJECT
public:
    QString id() const override { return QStringLiteral("ruler-pen"); }
    QString name() const override { return tr("Ruler Pen"); }
    Category category() const override { return Category::Utilities; }
    int order() const override { return 51; }
    QString description() const override
    {
        return tr(
            "Draw an editable guide. Turn on Align with Guides to trace it with Brush or Pencil.");
    }
    void activate() override
    {
        if (document())
            connect(document(), &Document::documentReset, this, &RulerPenTool::cancel);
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
        m_scale = canvas() ? std::max(.0001, canvas()->viewScale()) : 1.;
        m_samples = { StrokePoint { e.stagePos } };
        requestRepaint();
    }
    void move(const ToolEvent &e) override
    {
        if (m_samples.isEmpty() || QLineF(e.stagePos, m_samples.last().pos).length() * m_scale < 1.)
            return;
        if (m_samples.size() >= 4096) {
            for (int i = 1; i < 2048; ++i)
                m_samples[i] = m_samples[i * 2];
            m_samples.resize(2048);
        }
        m_samples.append(StrokePoint { e.stagePos });
        requestRepaint();
    }
    void release(const ToolEvent &e) override
    {
        if (m_samples.isEmpty() || !document())
            return;
        if (m_samples.last().pos != e.stagePos)
            m_samples.append(StrokePoint { e.stagePos });
        if (geom::polylineLength(m_samples) * m_scale >= 2.) {
            const auto points = geom::simplifyPoints(m_samples, (m_mode == 0 ? .6 : 2.) / m_scale);
            Guide g = Guide::create(types().at(m_mode));
            QPolygonF path;
            const int count = std::min(256, int(points.size()));
            for (int i = 0; i < count; ++i)
                path.append(points[i * (points.size() - 1) / std::max(1, count - 1)].pos);
            if (path.size() >= 2) {
                g.origin = g.type == Guide::Type::RadialCurve ? path.first()
                                                              : path.boundingRect().center();
                g.points.clear();
                for (const auto &point : std::as_const(path))
                    g.points.append(point - g.origin);
                document()->modifyGuides(
                    tr("Draw Ruler"), [&](QVector<Guide> &gs) { gs.append(g); });
                auto view = document()->viewOptions();
                view.showGuides = true;
                document()->setViewOptions(view);
            }
        }
        cancel();
    }
    void cancel() override
    {
        m_samples.clear();
        requestRepaint();
    }
    void paintOverlay(QPainter &p, const CanvasView &view) override
    {
        if (m_samples.isEmpty())
            return;
        p.save();
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(QColor(0, 170, 255), 1.5));
        p.drawPath(view.stageToView().map(geom::centerlinePath(m_samples, false, false)));
        p.restore();
    }
    QWidget *createOptionsWidget(QWidget *parent) override
    {
        auto *form = new OptionsForm(parent);
        form->addCombo(tr("Ruler"), names(), m_mode, [this](int i) { setMode(i); });
        form->addNote(description());
        return form;
    }
    QWidget *createOptionsBar(QWidget *parent) override
    {
        return makeBarCombo(
            tr("Ruler"), names(), m_mode, [this](int i) { setMode(i); }, nullptr, parent);
    }

private:
    static QVector<Guide::Type> types()
    {
        using T = Guide::Type;
        return { T::RulerPen, T::Curve, T::ParallelCurve, T::MultipleCurve, T::RadialCurve };
    }
    static QStringList names()
    {
        QStringList list;
        for (auto type : types())
            list.append(Guide::typeName(type));
        return list;
    }
    void setMode(int i)
    {
        if (i < 0 || i >= types().size() || i == m_mode)
            return;
        m_mode = i;
        emit optionsChanged();
    }
    QVector<StrokePoint> m_samples;
    double m_scale = 1.;
    int m_mode = 0;
};
WP_REGISTER_TOOL(RulerPenTool)
} // namespace wp
#include "RulerPenTool.moc"
