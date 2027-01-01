#pragma once

#include "agent/replay/Library.h"

#include <QHash>
#include <QStringList>
#include <QThreadPool>
#include <QWidget>

#include <functional>

class QFileSystemWatcher;
class QLabel;
class QLineEdit;
class QListWidget;
class QListWidgetItem;
class QPushButton;

namespace wp::agent {

// The recordings: a picture, name, date, length and size of each, to search,
// rename, open, export and delete. Not modal.
class RecordingsWindow : public QWidget {
    Q_OBJECT
public:
    // `active` says which recordings are being written now.
    explicit RecordingsWindow(std::function<QStringList()> active, QWidget *parent = nullptr);
    ~RecordingsWindow() override;
    // Those that are stopped and still being written.
    void setSaving(std::function<QStringList()> saving);

    QListWidget *list() const { return m_list; }
    void refresh(); // Looks at the folder again
    void open(const QString &database);
    void rename(const QString &database, const QString &name);
    // Without asking. False when a file could not be removed.
    bool remove(const QStringList &databases);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void add(const RecordingInfo &info);
    void describe(QListWidgetItem *item);
    void filter();
    void editName(QListWidgetItem *item);
    void askRemove(const QStringList &databases, const QString &question);
    void menuAt(const QPoint &at);
    QString current() const;

    std::function<QStringList()> m_active, m_saving;
    QLineEdit *m_search;
    QListWidget *m_list;
    QLabel *m_empty;
    QPushButton *m_open, *m_export, *m_delete, *m_deleteAll;
    QFileSystemWatcher *m_watcher;
    QThreadPool m_reader;
    QHash<QString, QListWidgetItem *> m_items;
};

} // namespace wp::agent
