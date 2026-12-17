#include "tools/CelNavigation.h"

#include "canvas/CanvasView.h"
#include "core/Document.h"
#include "render/Renderer.h"
#include "tools/Tool.h"
#include "tools/ToolRegistry.h"

#include <QCheckBox>
#include <QPainter>

#include <algorithm>
#include <cmath>

namespace wp {
namespace {
    // Render a tiny patch at the pointer. Test actual cel ink, not the
    // bounding box or an effect's halo. Masks on parent groups also apply.
    bool painted(const Scene &s, const Layer &l, int frame, QPointF point, double zoom)
    {
        if (!l.isEffectivelyVisible() || l.worldOpacity(frame) <= .001)
            return false;
        QImage patch(5, 5, QImage::Format_ARGB32_Premultiplied);
        patch.fill(Qt::transparent);
        QTransform t;
        t.translate(2.5, 2.5);
        t.scale(zoom, zoom);
        t.translate(-point.x(), -point.y());
        QPainter p(&patch);
        p.setTransform(t);
        p.setRenderHint(QPainter::Antialiasing, true);
        Renderer::Options opt;
        opt.applyEffects = false;
        Renderer::drawLayer(p, s, l, frame, opt);
        p.end();
        for (auto *group = l.parent; group; group = group->parent)
            if (group->hasActiveMask())
                Renderer::applyLayerMask(patch, *group, frame, t);
        return qAlpha(patch.pixel(2, 2)) > 0;
    }
}

class LayerPickerTool final : public Tool {
    Q_OBJECT
public:
    QString id() const override { return QStringLiteral("layer-picker"); }
    QString name() const override { return tr("Layer Picker"); }
    Category category() const override { return Category::Navigation; }
    int order() const override { return 30; }
    QString description() const override
    {
        return tr("Click visible artwork to select its layer. Alt-click cycles through overlapping "
                  "layers.");
    }
    void press(const ToolEvent &e) override
    {
        auto *doc = document();
        if (!doc || e.button != Qt::LeftButton)
            return;
        const int frame = doc->currentFrame();
        const auto &s = doc->scene();
        const auto *solo = s.findLayer(doc->viewOptions().soloLayer);
        const double zoom = canvas() ? canvas()->viewScale() : 1.;
        const bool cycle = e.modifiers.testFlag(Qt::AltModifier);
        QVector<Uid> hits;
        for (auto *l : s.layersInOrder()) {
            if (!l->isDrawingLayer() || l->selectionStore || !l->drawingAt(l->sourceFrame(frame))
                || (solo && solo != l && !solo->isAncestorOf(l)))
                continue;
            if (!painted(s, *l, frame, e.stagePos, zoom))
                continue;
            const auto *base = l->clipToBelow ? l->clipBase() : nullptr;
            if (base && !painted(s, *base, frame, e.stagePos, zoom))
                continue;
            hits.append(l->uid);
            if (!cycle)
                break;
        }
        if (!hits.isEmpty()) {
            const auto index = (hits.indexOf(doc->currentLayerUid()) + 1) % hits.size();
            doc->setCurrentLayer(hits[index]);
            doc->setCellSelection({ { hits[index] }, frame, frame });
        }
    }
};

class ScrubTool final : public Tool {
    Q_OBJECT
public:
    QString id() const override { return QStringLiteral("scrub"); }
    QString name() const override { return tr("Scrub Frames"); }
    Category category() const override { return Category::Navigation; }
    int order() const override { return 40; }
    QString description() const override
    {
        return tr("Drag horizontally to browse frames. Hold Shift when starting for finer control. "
                  "Esc restores the start frame.");
    }
    QCursor cursor() const override { return Qt::SizeHorCursor; }
    void activate() override
    {
        if (!document())
            return;
        connect(document(), &Document::documentReset, this, [this] { setPin(false); });
        connect(document(), &Document::sceneChanged, this, [this] {
            if (m_pin.layer && !pinned().layer)
                setPin(false);
        });
    }
    PinnedCel pinned() const
    {
        if (!m_pin.layer || !document())
            return { };
        const auto *l = document()->scene().findLayer(m_pin.layer);
        if (!l || !l->findDrawing(m_name))
            return { };
        const int f = l->exposure.value(m_pin.frame) == m_name ? m_pin.frame
                                                               : int(l->exposure.indexOf(m_name));
        return f < 0 ? PinnedCel { } : PinnedCel { m_pin.layer, f };
    }
    QWidget *createOptionsBar(QWidget *parent) override
    {
        auto *box = new QCheckBox(tr("Pin Current Cel"), parent);
        box->setToolTip(
            tr("Keep this drawing visible while you scrub. Switching tools unpins it."));
        box->setChecked(m_pin.layer != 0);
        connect(box, &QCheckBox::clicked, this, [this](bool on) { setPin(on); });
        return box;
    }
    QWidget *createOptionsWidget(QWidget *parent) override { return createOptionsBar(parent); }
    void press(const ToolEvent &e) override
    {
        if (!document() || e.button != Qt::LeftButton)
            return;
        m_initial = document()->currentFrame();
        m_x = e.viewPos.x();
        m_step = e.modifiers.testFlag(Qt::ShiftModifier) ? 24. : 8.;
    }
    void move(const ToolEvent &e) override
    {
        if (m_initial < 0 || !document())
            return;
        document()->setCurrentFrame(std::clamp(m_initial + qRound((e.viewPos.x() - m_x) / m_step),
            0, document()->scene().frameCount - 1));
        requestRepaint();
    }
    void release(const ToolEvent &e) override
    {
        move(e);
        m_initial = -1;
        requestRepaint();
    }
    void deactivate() override
    {
        m_initial = -1;
        if (document())
            document()->disconnect(this);
        m_pin = { };
        m_name.clear();
    }
    void cancel() override
    {
        if (m_initial >= 0 && document())
            document()->setCurrentFrame(m_initial);
        m_initial = -1;
        requestRepaint();
    }
    void paintOverlay(QPainter &p, const CanvasView &view) override
    {
        if (!document() || (m_initial < 0 && !m_pin.layer))
            return;
        const QRect box((view.width() - 240) / 2, 14, 240, 30);
        p.fillRect(box, QColor(24, 24, 24, 210));
        p.setPen(Qt::white);
        QString label = tr("Frame %1 / %2")
                            .arg(document()->currentFrame() + 1)
                            .arg(document()->scene().frameCount);
        if (m_pin.layer)
            label += tr(" · Pinned %1").arg(m_name);
        p.drawText(box, Qt::AlignCenter, label);
    }

private:
    void setPin(bool on)
    {
        m_pin = { };
        m_name.clear();
        if (on && document()) {
            const auto *l = document()->currentLayer();
            const int frame = l ? l->sourceFrame(document()->currentFrame()) : -1;
            if (const auto *drawing = l ? l->drawingAt(frame) : nullptr) {
                m_pin = { document()->currentLayerUid(), frame };
                m_name = drawing->name;
            } else
                showMessage(tr("Choose a cel to pin."));
        }
        emit optionsChanged();
        requestRepaint();
    }
    PinnedCel m_pin;
    QString m_name;
    double m_x = 0, m_step = 8;
    int m_initial = -1;
};
PinnedCel pinnedCel(const Tool *tool)
{
    const auto *scrub = qobject_cast<const ScrubTool *>(tool);
    return scrub ? scrub->pinned() : PinnedCel { };
}
WP_REGISTER_TOOL(LayerPickerTool)
WP_REGISTER_TOOL(ScrubTool)
} // namespace wp
#include "CelNavigation.moc"
