#include "core/Pages.h"

#include "core/Commands.h"
#include "core/Document.h"
#include "core/Scene.h"

#include <QRegularExpression>

#include <algorithm>

namespace wp {

namespace {

    constexpr int kGoToPageId = 0x5047; // Merges going from page to page

    const std::pair<ProjectKind, const char *> kKinds[] = { { ProjectKind::Animation, "animation" },
        { ProjectKind::Illustration, "illustration" }, { ProjectKind::Webtoon, "webtoon" },
        { ProjectKind::Slides, "slides" } };

} // namespace

QString projectKindId(ProjectKind kind)
{
    for (const auto &[k, id] : kKinds)
        if (k == kind)
            return QLatin1String(id);
    return QLatin1String(kKinds[0].second);
}

ProjectKind projectKindFromId(const QString &id)
{
    for (const auto &[k, name] : kKinds)
        if (id == QLatin1String(name))
            return k;
    return ProjectKind::Animation;
}

namespace pages {

    QStringList names(const Scene &scene)
    {
        QStringList out;
        for (const QString &name : scene.pageOrder)
            if (const Scene *page = find(scene, name); page && !page->symbol && !out.contains(name))
                out << name;
        // Pages from files and commands that know no order.
        if (!scene.symbol && !out.contains(scene.timelineName))
            out << scene.timelineName;
        for (const auto &[name, other] : scene.otherTimelines)
            if (!other->symbol && !out.contains(name))
                out << name;
        return out;
    }

    const Scene *find(const Scene &scene, const QString &name)
    {
        if (name == scene.timelineName)
            return &scene;
        const auto it = scene.otherTimelines.find(name);
        return it == scene.otherTimelines.end() ? nullptr : it->second.get();
    }

    QVector<Place> strip(const Scene &scene)
    {
        QVector<Place> out;
        if (scene.symbol)
            return out;
        double y = 0;
        int current = 0;
        for (const QString &name : names(scene)) {
            Place p;
            p.name = name;
            p.scene = find(scene, name);
            p.current = name == scene.timelineName;
            if (p.current)
                current = int(out.size());
            p.rect = QRectF(-p.scene->width / 2.0, y, p.scene->width, p.scene->height);
            y += p.scene->height;
            out << p;
        }
        // The edited page stays where its own camera shows it.
        const QRectF here = scene.cameraMatrixAt(0).mapRect(scene.cameraRect());
        const QPointF shift = here.center() - out[current].rect.center();
        for (Place &p : out) {
            p.rect.translate(shift);
            if (!p.current)
                p.toStage = p.scene->cameraMatrixAt(0).inverted()
                    * QTransform::fromTranslate(p.rect.center().x(), p.rect.center().y());
        }
        return out;
    }

} // namespace pages

// ---- Changing pages -------------------------------------------------------------------

QStringList Document::pages() const
{
    return pages::names(*m_scene);
}

int Document::currentPage() const
{
    return int(pages().indexOf(m_scene->timelineName));
}

void Document::setProjectKind(ProjectKind kind)
{
    if (kind == m_scene->kind)
        return;
    m_undo->push(new SnapshotCommand<int>(
        tr("Kind of Project"), int(m_scene->kind), int(kind), [this](const int &k) {
            m_scene->kind = ProjectKind(k);
            emit projectKindChanged();
            notifySceneSettingsChanged();
        }));
}

void Document::setPageOrder(const QStringList &order, const QString &text)
{
    m_undo->push(new SnapshotCommand<QStringList>(
        text, m_scene->pageOrder, order, [this](const QStringList &o) {
            m_scene->pageOrder = o;
            emit pagesChanged();
        }));
}

bool Document::goToPage(int index)
{
    const QStringList all = pages();
    if (index < 0 || index >= all.size())
        return false;
    if (all[index] == m_scene->timelineName)
        return true;
    const QString from = m_scene->timelineName;
    const Uid layer = m_currentLayer;
    // Leafing through the pages is one step to undo, not one for each page.
    m_undo->push(new SnapshotCommand<QString>(
        tr("Go to Page"), from, all[index],
        [this, from, layer](const QString &name) {
            if (name == m_scene->timelineName)
                return;
            activateTimeline(name);
            if (name == from && m_scene->findLayer(layer))
                setCurrentLayer(layer);
            emit pagesChanged();
        },
        kGoToPageId, QStringLiteral("page")));
    return true;
}

QString Document::pageWord(ProjectKind kind)
{
    return kind == ProjectKind::Slides   ? tr("Slide %1")
        : kind == ProjectKind::Webtoon   ? tr("Part %1")
        : kind == ProjectKind::Animation ? tr("Timeline %1")
                                         : tr("Page %1");
}

QString Document::freePageName() const
{
    const QString word = pageWord(m_scene->kind);
    const QStringList all = pages();
    int n = int(all.size()) + 1;
    while (all.contains(word.arg(n)))
        ++n;
    return word.arg(n);
}

bool Document::addPage(int after, bool duplicate)
{
    QStringList order = pages();
    after = std::clamp(after, -1, int(order.size()) - 1);
    const QString name = freePageName();
    beginMacro(duplicate ? tr("Duplicate Page") : tr("New Page"));
    if (duplicate && after >= 0)
        goToPage(after);
    order.insert(after + 1, name);
    const bool added = addTimeline(name, duplicate);
    if (added)
        setPageOrder(order, tr("New Page"));
    endMacro();
    return added;
}

bool Document::removePage(int index)
{
    QStringList order = pages();
    if (order.size() < 2 || index < 0 || index >= order.size())
        return false;
    beginMacro(tr("Delete Page"));
    if (index == currentPage())
        goToPage(index + 1 < order.size() ? index + 1 : index - 1);
    const QString name = order.takeAt(index);
    removeTimeline(name);
    setPageOrder(order, tr("Delete Page"));
    endMacro();
    return true;
}

bool Document::movePage(int from, int to)
{
    QStringList order = pages();
    if (from < 0 || from >= order.size() || to < 0 || to >= order.size() || from == to)
        return false;
    order.move(from, to);
    setPageOrder(order, tr("Move Page"));
    return true;
}

bool Document::renamePage(int index, const QString &requested)
{
    QStringList order = pages();
    const QString name = requested.trimmed();
    if (index < 0 || index >= order.size() || order[index] == name)
        return false;
    // Names belong to the edited page, so go there and back.
    const int here = currentPage();
    beginMacro(tr("Rename Page"));
    goToPage(index);
    const bool renamed = renameTimeline(name);
    if (renamed) {
        order[index] = name;
        setPageOrder(order, tr("Rename Page"));
    }
    goToPage(here);
    endMacro();
    return renamed;
}

bool Document::setPageHeight(int height)
{
    height = std::clamp(height, 16, 16384);
    const int more = height - m_scene->height;
    if (!more)
        return false;
    beginMacro(tr("Page Height"));
    setSceneSettings(m_scene->width, height, m_scene->fps, m_scene->frameCount, m_scene->backgroundColor);
    // The paper grows at its lower edge; what is drawn stays where it is.
    modifyCamera(tr("Page Height"), [more](LayerTransform &camera) {
        AnimatedValue &y = camera.channel(Channel::PosY);
        y.setBaseValue(y.valueAt(0) + more / 2.0);
    });
    endMacro();
    return true;
}

void Document::setPageSeconds(double seconds)
{
    seconds = std::clamp(seconds, 0.0, 600.0);
    if (seconds == m_scene->pageSeconds)
        return;
    m_undo->push(new SnapshotCommand<double>(
        tr("Time of the Slide"), m_scene->pageSeconds, seconds,
        [this](const double &s) {
            m_scene->pageSeconds = s;
            emit pagesChanged();
        },
        kGoToPageId + 2, m_scene->timelineName));
}

void Document::setPageNotes(const QString &notes)
{
    if (notes == m_scene->pageNotes)
        return;
    m_undo->push(new SnapshotCommand<QString>(
        tr("Page Notes"), m_scene->pageNotes, notes,
        [this](const QString &n) {
            m_scene->pageNotes = n;
            emit pagesChanged();
        },
        kGoToPageId + 1, m_scene->timelineName));
}

} // namespace wp
