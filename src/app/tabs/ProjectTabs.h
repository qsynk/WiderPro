#pragma once

#include "canvas/CanvasView.h"
#include "core/ProjectSession.h"
#include "io/ProjectContainer.h"

#include <QImage>
#include <QLockFile>
#include <QObject>
#include <QString>
#include <QStringList>

#include <memory>
#include <vector>

namespace wp {

class MainWindow;

// What the window knows about each open project, in front or not.
struct OpenProject {
    quint64 number = 0; // Tells saves apart
    std::unique_ptr<ProjectSession> session; // Null for the one in front
    // The file of a project that was open last time and is read only when one
    // goes there: five films at once would fill the memory of a small computer.
    QString asleep;

    // Saving
    std::shared_ptr<io::SaveCache> cache = std::make_shared<io::SaveCache>();
    quint64 autosaved = 0; // Document::editSerial() of the last autosave
    QString untitled; // Its autosave file while it has no name
    std::unique_ptr<QLockFile> untitledLock;
    // The document counts edits of whatever is in front. What this project was
    // put aside with, and what the count was when it came back, are one state.
    quint64 asideSerial = 0, backSerial = 0;

    // Where one was
    CanvasView::View view;
    QString workspace;
    bool kept = false; // Has something in it although nothing was changed
};

// Several projects in one window. There is one Document; the project in front
// lives in it, the others wait as sessions with their own history.
class ProjectTabs : public QObject {
    Q_OBJECT

public:
    explicit ProjectTabs(MainWindow *window);
    ~ProjectTabs() override;

    int count() const { return int(m_tabs.size()); }
    int current() const { return m_current; }
    OpenProject &front() { return *m_tabs[size_t(m_current)]; }
    OpenProject *at(int index);
    OpenProject *find(quint64 number);
    int indexOf(const QString &path) const; // -1: not open

    QString name(int index) const;
    QString path(int index) const;
    bool isModified(int index) const;

    // Shows a project that was made or read, in a tab of its own; the one that
    // is open makes room only when nobody has done anything in it. `kept`: it
    // has content that is in no project file yet.
    void open(std::unique_ptr<Scene> scene, const QString &path = {}, bool kept = false);
    bool activate(int index);
    void step(int by); // To the next one, around the end
    void move(int from, int to);
    // Asks when something is not saved; false when the user wants to stay.
    bool close(int index);
    void drop(int index); // Without a question
    bool closeOthers(int index);
    // For closing the window: every project that is not saved is shown and asked
    // about. Nothing is closed yet.
    bool mayCloseAll();

    // The projects of last time, in their order, with the one in front read.
    void restoreLast();
    bool hasLast() const { return !m_last.isEmpty(); }
    // The one that was closed last comes back (only projects with a file).
    bool reopenClosed();
    bool hasClosed() const { return !m_closed.isEmpty(); }

signals:
    void changed(); // Which there are, their names, or which is in front

private:
    bool isUntouched() const;
    bool wake(int index);
    int placeOf(const OpenProject *project) const;
    void remember();
    template <class Swap> void swapFront(int to, Swap swap);

    MainWindow *m_window;
    std::vector<std::unique_ptr<OpenProject>> m_tabs;
    int m_current = 0;
    quint64 m_lastNumber = 1;
    bool m_switching = false;
    QStringList m_last, m_closed;
    int m_lastFront = 0;
};

} // namespace wp
