#pragma once

#include <QHash>
#include <QImage>
#include <QListWidget>
#include <QString>
#include <QStringList>

namespace wp {

class Scene;

// Pictures and marks of saved projects for the start screen.
namespace recent {
    QString thumbnailPath(const QString &projectFile);
    // A small picture of the project, which also remembers its kind.
    void saveThumbnail(const Scene &scene, int frame, const QString &projectFile);
} // namespace recent

// What was worked on last, as a gallery of pictures. It is as high as its
// pictures need, so that the page around it scrolls. Unsaved work that was left
// by a program that did not close properly comes first. Files are looked at
// and pictures read in the background.
class RecentList : public QListWidget {
    Q_OBJECT

public:
    explicit RecentList(QWidget *parent = nullptr);

    void reload(); // Reads the lists again and looks at the files
    void setSearch(const QString &text);
    void setSortByName(bool byName);
    QStringList shownFiles() const;
    bool loading() const { return m_waiting > 0; }
    bool isEmptyList() const { return m_entries.isEmpty(); }

    void setPinned(const QString &file, bool on);
    void removeRecent(const QString &file);
    bool isRecovery(const QString &file) const;

signals:
    void openRequested(const QString &file);
    void recoverRequested(const QString &autosave);
    void changed(); // The rows were filled again

protected:
    void keyPressEvent(QKeyEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;

private:
    struct Entry {
        QString path;
        QDateTime modified;
        QImage picture;
        QString kind; // projectKindId, empty when not known
        bool unsaved = false; // An autosave of a project that was never saved
        bool newerAutosave = false;
        bool pinned = false;
    };
    friend class RecentDelegate;
    void fill();
    void arrange(); // As many equal columns as fit
    void activate(const QString &file);
    void showMenu(const QString &file, const QPoint &global);
    const Entry *entry(const QString &file) const;

    QVector<Entry> m_entries;
    QString m_search;
    bool m_byName = false;
    int m_generation = 0, m_waiting = 0;
};

} // namespace wp
