#include "app/tabs/ProjectTabs.h"

#include "app/MainWindow.h"
#include "app/PlaybackController.h"
#include "app/Preferences.h"
#include "app/shell/PageManager.h"
#include "core/Document.h"
#include "tools/Tool.h"
#include "tools/ToolManager.h"

#include <QFile>
#include <QFileInfo>
#include <QScopedValueRollback>
#include <QSettings>

#include <algorithm>
#include <utility>

namespace wp {

namespace {
    const char *const kProjects = "startup/projects";
    const char *const kFront = "startup/project";
    constexpr int kClosedKept = 20;
}

ProjectTabs::ProjectTabs(MainWindow *window)
    : QObject(window)
    , m_window(window)
{
    m_tabs.push_back(std::make_unique<OpenProject>());
    front().number = m_lastNumber;
    Document *doc = window->document();
    // Replaced in its place: it is another project from here on.
    connect(doc, &Document::projectReplaced, this, [this] {
        if (m_switching)
            return;
        OpenProject &p = front();
        p.number = ++m_lastNumber;
        p.cache = std::make_shared<io::SaveCache>();
        p.autosaved = 0;
        p.kept = false;
        emit changed();
    });
    for (auto signal : { &Document::documentReset, &Document::sceneSettingsChanged })
        connect(doc, signal, this, [this] {
            if (!m_switching)
                emit changed();
        });
    connect(doc, &Document::modifiedChanged, this, [this] {
        if (!m_switching)
            emit changed();
    });
    connect(doc, &Document::filePathChanged, this, [this] {
        if (!m_switching)
            emit changed();
    });
    const QSettings &kept = Preferences::instance()->settings();
    m_last = kept.value(QLatin1String(kProjects)).toStringList();
    m_lastFront = kept.value(QLatin1String(kFront)).toInt();
    connect(this, &ProjectTabs::changed, this, &ProjectTabs::remember);
}

ProjectTabs::~ProjectTabs() = default;

// At every change, so that it is right after a power cut as well.
void ProjectTabs::remember()
{
    // Started by a connected app: that is not where the person was.
    if (m_window->property("mcpStartup").toBool())
        return;
    QStringList files;
    int front = 0;
    for (int i = 0; i < count(); ++i) {
        if (const QString file = path(i); !file.isEmpty()) {
            if (i <= m_current)
                front = int(files.size());
            files << file;
        }
    }
    // Written past Preferences::changed: these are names of files, which are
    // nobody's business.
    QSettings &to = Preferences::instance()->settings();
    if (to.value(QLatin1String(kProjects)).toStringList() != files)
        to.setValue(QLatin1String(kProjects), files);
    if (to.value(QLatin1String(kFront)).toInt() != front)
        to.setValue(QLatin1String(kFront), front);
}

int ProjectTabs::placeOf(const OpenProject *project) const
{
    for (int i = 0; i < count(); ++i)
        if (m_tabs[size_t(i)].get() == project)
            return i;
    return -1;
}

void ProjectTabs::restoreLast()
{
    QStringList files;
    int front = 0;
    const QStringList last = std::exchange(m_last, {});
    for (int i = 0; i < last.size(); ++i) {
        if (indexOf(last[i]) >= 0)
            continue;
        if (i == m_lastFront)
            front = int(files.size());
        files << last[i];
    }
    // The others are looked for when one goes there: a drive may be slow or off.
    while (!files.isEmpty() && !QFileInfo::exists(files[front])) {
        files.removeAt(front);
        front = std::min(front, std::max(0, int(files.size()) - 1));
    }
    if (files.isEmpty())
        return;
    const int first = count();
    for (const QString &file : std::as_const(files)) {
        auto project = std::make_unique<OpenProject>();
        project->number = ++m_lastNumber;
        project->asleep = file;
        m_tabs.push_back(std::move(project));
    }
    emit changed();
    activate(first + front);
}

bool ProjectTabs::reopenClosed()
{
    while (!m_closed.isEmpty())
        if (const QString file = m_closed.takeLast(); QFileInfo::exists(file))
            return m_window->openFile(file);
    return false;
}

// Reads the file of a project that is only a name so far.
bool ProjectTabs::wake(int index)
{
    // It leaves its place meanwhile: opening would find it there.
    auto place = std::move(m_tabs[size_t(index)]);
    m_tabs.erase(m_tabs.begin() + index);
    if (index < m_current)
        --m_current;
    const int before = count(), from = m_current;
    if (!m_window->openFile(place->asleep)) {
        // Still there for another try, unless the file is gone.
        if (QFileInfo::exists(place->asleep)) {
            m_tabs.insert(m_tabs.begin() + index, std::move(place));
            if (index <= m_current)
                ++m_current;
        }
        emit changed();
        return false;
    }
    // An untouched project made room for it.
    if (count() == before && from < index)
        --index;
    move(m_current, std::min(index, count() - 1));
    return true;
}

OpenProject *ProjectTabs::at(int index)
{
    return index >= 0 && index < count() ? m_tabs[size_t(index)].get() : nullptr;
}

OpenProject *ProjectTabs::find(quint64 number)
{
    for (const auto &p : m_tabs)
        if (p->number == number)
            return p.get();
    return nullptr;
}

QString ProjectTabs::path(int index) const
{
    if (index < 0 || index >= count())
        return {};
    if (index == m_current)
        return m_window->document()->filePath();
    const OpenProject &project = *m_tabs[size_t(index)];
    return project.session ? project.session->path : project.asleep;
}

int ProjectTabs::indexOf(const QString &path) const
{
    if (path.isEmpty())
        return -1;
    const QFileInfo wanted(path);
    for (int i = 0; i < count(); ++i)
        if (const QString open = this->path(i); !open.isEmpty() && QFileInfo(open) == wanted)
            return i;
    return -1;
}

QString ProjectTabs::name(int index) const
{
    if (index < 0 || index >= count())
        return {};
    if (const QString file = path(index); !file.isEmpty())
        return QFileInfo(file).completeBaseName();
    const Scene &scene = index == m_current ? m_window->document()->scene() : *m_tabs[size_t(index)]->session->scene;
    return scene.name.isEmpty() ? tr("Untitled") : scene.name;
}

bool ProjectTabs::isModified(int index) const
{
    if (index < 0 || index >= count())
        return false;
    if (index == m_current)
        return m_window->document()->isModified();
    const OpenProject &project = *m_tabs[size_t(index)];
    return project.session && project.session->isModified();
}

bool ProjectTabs::isUntouched() const
{
    Document *doc = m_window->document();
    return doc->filePath().isEmpty() && !doc->isModified() && doc->undoStack()->count() == 0
        && !m_tabs[size_t(m_current)]->kept;
}

// Puts the front project aside and tab `to` in its place. `swap` exchanges them
// in the document and returns the session that was there.
template <class Swap>
void ProjectTabs::swapFront(int to, Swap swap)
{
    Document *doc = m_window->document();
    CanvasView *canvas = m_window->canvas();
    m_window->leaveCanvasOnly();
    m_window->playback()->stop();
    // What a tool holds unfinished belongs to the project it is in. As when
    // another tool is chosen: text is kept, half a stroke is not.
    Tool *tool = m_window->tools()->currentTool();
    if (tool) {
        tool->deactivate();
        tool->cancel();
    }
    {
        const QScopedValueRollback<bool> switching(m_switching, true);
        OpenProject &old = front();
        old.view = canvas->view();
        if (m_window->pages())
            old.workspace = m_window->pages()->currentPage();
        const quint64 serial = doc->editSerial();
        m_current = to;
        old.session = swap();
        old.asideSerial = serial;
    }
    if (tool)
        tool->activate();
}

void ProjectTabs::open(std::unique_ptr<Scene> scene, const QString &path, bool kept)
{
    Document *doc = m_window->document();
    if (isUntouched()) {
        m_window->playback()->stop();
        doc->resetScene(std::move(scene), path);
    } else {
        // Beside the one it was opened from.
        const int to = m_current + 1;
        auto fresh = std::make_unique<OpenProject>();
        fresh->number = ++m_lastNumber;
        m_tabs.insert(m_tabs.begin() + to, std::move(fresh));
        swapFront(to, [&] { return doc->openBeside(std::move(scene), path); });
    }
    front().kept = kept;
    m_window->saveAsideSoon();
    emit changed();
}

bool ProjectTabs::activate(int index)
{
    if (!at(index))
        return false;
    if (index == m_current) {
        m_window->leaveStart();
        return true;
    }
    if (!at(index)->asleep.isEmpty())
        return wake(index);
    Document *doc = m_window->document();
    OpenProject &next = *at(index);
    m_window->wantWorkspace(next.workspace);
    swapFront(index, [&] { return doc->exchange(std::move(next.session)); });
    // It was put aside with one count of edits and is back with another.
    const quint64 now = doc->editSerial();
    next.autosaved = next.autosaved == next.asideSerial ? now : 0;
    next.backSerial = now;
    m_window->canvas()->setView(next.view);
    m_window->saveAsideSoon();
    emit changed();
    return true;
}

void ProjectTabs::step(int by)
{
    if (count() > 1)
        activate(((m_current + by) % count() + count()) % count());
}

void ProjectTabs::move(int from, int to)
{
    if (!at(from) || !at(to) || from == to)
        return;
    auto tab = std::move(m_tabs[size_t(from)]);
    m_tabs.erase(m_tabs.begin() + from);
    m_tabs.insert(m_tabs.begin() + to, std::move(tab));
    if (m_current == from)
        m_current = to;
    else if (from < m_current && to >= m_current)
        --m_current;
    else if (from > m_current && to <= m_current)
        ++m_current;
    emit changed();
}

bool ProjectTabs::close(int index)
{
    if (!at(index))
        return false;
    // One should see what the question is about.
    if (isModified(index)) {
        if (!activate(index) || !m_window->maybeSave())
            return false;
        index = m_current;
    }
    drop(index);
    return true;
}

void ProjectTabs::drop(int index)
{
    OpenProject *gone = at(index);
    if (!gone)
        return;
    if (const QString file = path(index); !file.isEmpty()) {
        m_closed.removeAll(file);
        m_closed << file;
        if (m_closed.size() > kClosedKept)
            m_closed.removeFirst();
    }
    if (index == m_current && count() > 1) {
        // To the next one, or the one before. A file that cannot be read any more
        // is passed over.
        std::vector<const OpenProject *> others;
        for (int i = index + 1; i < count(); ++i)
            others.push_back(at(i));
        for (int i = index - 1; i >= 0; --i)
            others.push_back(at(i));
        for (const OpenProject *other : others)
            if (const int i = placeOf(other); i >= 0 && activate(i))
                break;
        index = placeOf(gone);
    }
    if (index == m_current) {
        m_window->forgetAutosave(*gone);
        m_window->document()->resetScene(m_window->emptyScene());
        m_window->showStart(false);
        return;
    }
    m_window->forgetAutosave(*gone);
    // The artwork goes at once: that is why one closes a project.
    m_tabs.erase(m_tabs.begin() + index);
    if (index < m_current)
        --m_current;
    emit changed();
}

bool ProjectTabs::closeOthers(int index)
{
    OpenProject *stays = at(index);
    if (!stays)
        return false;
    // First those that were not even read, so that none is read to be closed.
    for (int i = count() - 1; i >= 0; --i)
        if (at(i) != stays && !at(i)->asleep.isEmpty())
            drop(i);
    for (int i = count() - 1; i >= 0; --i)
        if (at(i) != stays && !close(i))
            return false;
    for (int i = 0; i < count(); ++i)
        if (at(i) == stays)
            return activate(i);
    return true;
}

bool ProjectTabs::mayCloseAll()
{
    const int first = m_current;
    for (int k = 0; k < count(); ++k) {
        const int i = (first + k) % count();
        if (isModified(i) && (!activate(i) || !m_window->maybeSave()))
            return false;
    }
    return true;
}

} // namespace wp
