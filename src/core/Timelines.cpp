#include "core/Commands.h"
#include "core/Document.h"
#include "core/PageImport.h"
#include "core/Symbols.h"

namespace wp {
namespace {

    bool available(const Scene &s, const QString &name)
    {
        if (name.isEmpty() || name.size() > 128 || name.contains(QLatin1Char('\n'))
            || name.contains(QLatin1Char('\r')) || name == s.timelineName)
            return false;
        return !s.otherTimelines.contains(name);
    }

    std::unique_ptr<Scene> newTimeline(const Scene &s, bool duplicate)
    {
        auto copy = Scene::createDefault();
        copy->width = s.width;
        copy->height = s.height;
        copy->fps = s.fps;
        copy->backgroundColor = s.backgroundColor;
        copy->palettes = s.palettes;
        copy->cut = s.cut;
        if (duplicate) {
            copy->root = s.root->clone(false);
            copy->camera = s.camera;
            copy->cameraShake = s.cameraShake;
            copy->rig = s.rig;
            copy->root->stage = copy.get();
            copy->guides = s.guides;
            copy->timesheet = s.timesheet;
            copy->sound = s.sound;
            copy->marks = s.marks;
            copy->colourModel = s.colourModel;
            copy->nodes = s.nodes; // The layers keep their numbers
        }
        copy->setFrameCount(s.frameCount);
        return copy;
    }

} // namespace

// Move entire trees instead of deserialising snapshots. Earlier undo commands
// can still reference the exact same layer objects when we switch back.
bool Document::swapTimeline(const QString &name)
{
    auto &others = m_scene->otherTimelines;
    auto node = others.extract(name);
    if (node.empty())
        return false;
    auto next = std::move(node.mapped());
    next->otherTimelines = std::move(others);
    others.clear();
    next->name = m_scene->name;
    next->kind = m_scene->kind;
    next->pageOrder = std::exchange(m_scene->pageOrder, {});
    // A symbol has no colours of its own: going in and out takes them along.
    if (next->symbol || m_scene->symbol) {
        PaletteList colours = m_scene->palettes;
        pageimport::mergePalettes(colours, next->palettes);
        next->palettes = std::move(colours);
    }
    const auto previous = m_scene->timelineName;
    next->otherTimelines.emplace(previous, std::move(m_scene));
    m_scene = std::move(next);
    symbols::link(*m_scene);
    return true;
}

void Document::activateTimeline(const QString &name)
{
    if (!swapTimeline(name))
        return;
    const ColorId colour = m_color;
    resetEditingState();
    // Pages share their colours: what is in hand stays in hand.
    if (isFreeColor(colour) || m_scene->palettes.resolve(colour))
        m_color = colour;
    emit timesheetChanged();
    emit cameraChanged();
    emit guidesChanged();
    emit colourModelChanged();
    emit cutInfoChanged();
}

void Document::leaveSymbolScene()
{
    for (const auto &[name, other] : m_scene->otherTimelines)
        if (!other->symbol) {
            const QString page = name;
            swapTimeline(page);
            return;
        }
}

bool Document::switchTimeline(const QString &name)
{
    if (!m_scene->otherTimelines.contains(name))
        return false;
    const auto oldName = m_scene->timelineName;
    const auto layer = m_currentLayer;
    const auto frame = m_frame;
    const auto selection = m_selection;
    const auto cells = m_cells;
    auto apply = [this, oldName, layer, frame, selection, cells](const QString &target) {
        activateTimeline(target);
        if (target == oldName) {
            setCurrentLayer(layer);
            setCurrentFrame(frame);
            setCellSelection(cells);
            m_selection = selection;
            emit selectionChanged();
        }
    };
    m_undo->push(new SnapshotCommand<QString>(tr("Switch Timeline"), oldName, name, apply));
    return true;
}

bool Document::addTimeline(const QString &requested, bool duplicate)
{
    const auto name = requested.trimmed();
    if (!available(*m_scene, name))
        return false;
    auto created = std::make_shared<std::unique_ptr<Scene>>(newTimeline(*m_scene, duplicate));
    (*created)->timelineName = name;
    const QString text = duplicate ? tr("Duplicate Timeline") : tr("New Timeline");
    beginMacro(text);
    m_undo->push(new SnapshotCommand<bool>(text, false, true, [this, name, created](bool add) {
        if (add)
            m_scene->otherTimelines.emplace(name, std::move(*created));
        else
            *created = std::move(m_scene->otherTimelines.extract(name).mapped());
        symbols::link(*m_scene);
        notifySceneSettingsChanged();
    }));
    switchTimeline(name);
    endMacro();
    return true;
}

QString Document::addTimelineScene(const QString &requested, std::unique_ptr<Scene> scene)
{
    QString base = requested.simplified().left(120), name = base;
    if (base.isEmpty())
        base = name = tr("Timeline");
    for (int n = 2; !available(*m_scene, name); ++n)
        name = QStringLiteral("%1 %2").arg(base).arg(n);
    scene->timelineName = name;
    auto held = std::make_shared<std::unique_ptr<Scene>>(std::move(scene));
    m_undo->push(new SnapshotCommand<bool>(tr("New Timeline"), false, true, [this, name, held](bool add) {
        if (add)
            m_scene->otherTimelines.emplace(name, std::move(*held));
        else
            *held = std::move(m_scene->otherTimelines.extract(name).mapped());
        symbols::link(*m_scene);
        notifySceneSettingsChanged();
    }));
    return name;
}

bool Document::renameTimeline(const QString &requested)
{
    const auto name = requested.trimmed();
    if (!available(*m_scene, name))
        return false;
    m_undo->push(new SnapshotCommand<QString>(
        tr("Rename Timeline"), m_scene->timelineName, name, [this](const QString &n) {
            m_scene->timelineName = n;
            notifySceneSettingsChanged();
        }));
    return true;
}

bool Document::removeTimeline(const QString &name)
{
    if (!m_scene->otherTimelines.contains(name))
        return false;
    auto removed = std::make_shared<std::unique_ptr<Scene>>();
    m_undo->push(new SnapshotCommand<bool>(
        tr("Delete Timeline"), false, true, [this, name, removed](bool remove) {
            if (remove)
                *removed = std::move(m_scene->otherTimelines.extract(name).mapped());
            else
                m_scene->otherTimelines.emplace(name, std::move(*removed));
            symbols::link(*m_scene);
            notifySceneSettingsChanged();
        }));
    return true;
}

} // namespace wp
