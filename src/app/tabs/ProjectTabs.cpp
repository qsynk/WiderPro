#include "app/tabs/ProjectTabs.h"

#include "app/MainWindow.h"
#include "app/PlaybackController.h"
#include "app/shell/PageManager.h"
#include "core/Document.h"
#include "tools/Tool.h"
#include "tools/ToolManager.h"

#include <QFile>
#include <QFileInfo>
#include <QScopedValueRollback>

#include <algorithm>

namespace wp {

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
}

ProjectTabs::~ProjectTabs() = default;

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
    return index == m_current ? m_window->document()->filePath() : m_tabs[size_t(index)]->session->path;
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
    return index == m_current ? m_window->document()->isModified() : m_tabs[size_t(index)]->session->isModified();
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
    if (count() == 1) {
        m_window->forgetAutosave(*gone);
        m_window->document()->resetScene(m_window->emptyScene());
        m_window->showStart(false);
        return;
    }
    if (index == m_current)
        activate(index + 1 < count() ? index + 1 : index - 1);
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
