#include "tools/symbols/SymbolEditing.h"

#include "core/Document.h"
#include "core/Symbols.h"
#include "render/Renderer.h"

#include <QImage>
#include <QPainter>

namespace wp {

namespace {

    // The timeline of that name, wherever it is held now.
    const Scene *timeline(const Scene &scene, const QString &name)
    {
        return pages::find(scene, name);
    }

    QString firstPage(const Scene &scene)
    {
        const QStringList names = pages::names(scene);
        return names.isEmpty() ? QString() : names.first();
    }

    Uid pick(const Scene &scene, const Layer &parent, int frame, const QPointF &stage)
    {
        for (const auto &child : parent.children) { // Front to back
            if (!child->visible || child->selectionStore)
                continue;
            if (child->type != LayerType::Instance) {
                if (const Uid inside = pick(scene, *child, frame, stage))
                    return inside;
                continue;
            }
            if (child->isEffectivelyLocked())
                continue;
            // Draws the instance alone around the point and looks for paint.
            QImage dot(5, 5, QImage::Format_ARGB32_Premultiplied);
            dot.fill(Qt::transparent);
            {
                QPainter p(&dot);
                p.translate(2.5 - stage.x(), 2.5 - stage.y());
                Renderer::Options options;
                Renderer::drawLayer(p, scene, *child, frame, options);
            }
            for (int y = 0; y < dot.height(); ++y)
                for (int x = 0; x < dot.width(); ++x)
                    if (qAlpha(dot.pixel(x, y)) > 20)
                        return child->uid;
        }
        return 0;
    }

} // namespace

SymbolEditing::SymbolEditing(Document &doc)
    : QObject(&doc)
    , m_doc(doc)
{
    connect(&doc, &Document::documentReset, this, &SymbolEditing::check);
    connect(&doc, &Document::sceneSettingsChanged, this, &SymbolEditing::changed);
    connect(&doc, &Document::projectReplaced, this, [this] { m_steps.clear(); });
}

SymbolEditing &SymbolEditing::of(Document &doc)
{
    if (auto *have = doc.findChild<SymbolEditing *>(QString(), Qt::FindDirectChildrenOnly))
        return *have;
    return *new SymbolEditing(doc);
}

void SymbolEditing::check()
{
    emit changed();
}

QVector<SymbolEditing::Step> SymbolEditing::path() const
{
    const Scene &scene = m_doc.scene();
    if (!scene.symbol)
        return {};
    // Undo and redo switch timelines behind our back: the steps that lead to
    // where we are now still hold.
    for (qsizetype i = m_steps.size() - 1; i >= 0; --i)
        if (m_steps[i].into == scene.timelineName)
            return m_steps.mid(0, i + 1);
    return { { firstPage(scene), 0, 0, scene.timelineName } };
}

bool SymbolEditing::enter(Uid uid)
{
    Scene &scene = m_doc.scene();
    const Layer *layer = scene.findLayer(uid);
    if (!layer || layer->type != LayerType::Instance)
        return false;
    const Scene *sym = symbols::find(scene, layer->instance.symbol);
    if (!sym || sym == &scene)
        return false;
    const QString name = sym->timelineName;
    const int local = layer->instance.localFrame(m_doc.currentFrame(), sym->frameCount);
    QVector<Step> steps = path();
    steps << Step { scene.timelineName, uid, m_doc.currentFrame(), name };
    m_steps = steps;
    if (!m_doc.switchTimeline(name))
        return false;
    m_doc.setCurrentFrame(local);
    emit changed();
    return true;
}

bool SymbolEditing::open(Uid id)
{
    Scene &scene = m_doc.scene();
    const Scene *sym = symbols::find(scene, id);
    if (!sym || sym == &scene)
        return sym == &scene;
    const QString name = sym->timelineName;
    QVector<Step> steps = path();
    steps << Step { scene.timelineName, 0, m_doc.currentFrame(), name };
    m_steps = steps;
    if (!m_doc.switchTimeline(name))
        return false;
    emit changed();
    return true;
}

bool SymbolEditing::leave(int levels)
{
    const QVector<Step> steps = path();
    if (steps.isEmpty())
        return false;
    const qsizetype at = levels < 0 ? 0 : std::max<qsizetype>(0, steps.size() - std::max(1, levels));
    const Step back = steps[at];
    m_steps = steps.mid(0, at);
    const QString to = timeline(m_doc.scene(), back.from) ? back.from : firstPage(m_doc.scene());
    if (!m_doc.switchTimeline(to))
        return false;
    m_doc.setCurrentFrame(back.frame);
    if (m_doc.layer(back.instance))
        m_doc.setCurrentLayer(back.instance);
    emit changed();
    return true;
}

Uid SymbolEditing::instanceAt(const QPointF &stage) const
{
    const Scene &scene = m_doc.scene();
    return pick(scene, *scene.root, m_doc.currentFrame(), stage);
}

void SymbolEditing::paintContext(QPainter &p) const
{
    const QVector<Step> steps = path();
    if (steps.isEmpty())
        return;
    const Step &step = steps.last();
    const Scene &scene = m_doc.scene();
    const Scene *outer = timeline(scene, step.from);
    const Layer *instance = outer ? outer->findLayer(step.instance) : nullptr;
    if (!instance)
        return;
    bool turns = false;
    const QTransform back = instance->worldTransform(step.frame).inverted(&turns);
    if (!turns)
        return;
    p.save();
    p.setTransform(back * p.transform());
    Renderer::Options options;
    options.palettes = &scene.palettes;
    const Uid hidden = step.instance;
    // Neither the instance that was entered nor any other that shows what is
    // being edited: the picture behind then stays as it is while drawing.
    options.filter = [hidden, &scene](const Layer &l) {
        return l.uid != hidden
            && !(l.type == LayerType::Instance && symbols::shows(scene, l.instance.symbol, scene.symbolId));
    };
    p.setOpacity(0.28);
    Renderer::drawLayer(p, *outer, *outer->root, step.frame, options);
    p.restore();
}

} // namespace wp
