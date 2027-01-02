#pragma once

#include "core/Types.h"
#include "panels/PanelRegistry.h"
#include "panels/library/LibraryStore.h"

#include <QHash>
#include <QImage>
#include <QList>
#include <QPointer>
#include <QTimer>
#include <QUrl>
#include <QVector>
#include <QWidget>

#include <memory>

class QLabel;
class QListWidget;
class QListWidgetItem;
class QMenu;
class QToolButton;

namespace wp {

class Document;

namespace kit {
    class Chips;
    class IconButton;
    class PanelBar;
}

class LibraryPanel : public QWidget {
    Q_OBJECT

public:
    LibraryPanel(Document *doc, QWidget *parent = nullptr);

    void refresh();
    // The window and canvas, for what needs them (3D objects, dialogs).
    void setContext(const AppContext &ctx) { m_ctx = ctx; }
    void showTab(const QString &id); // "project" or "computer"
    void showGroup(const QString &group); // Of materials on the computer; empty: all
    void openFolder(const QString &folder);
    QStringList names() const; // As listed
    void takeFiles(const QList<QUrl> &urls);

protected:
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dropEvent(QDropEvent *event) override;

private:
    QString root() const;
    QString computerDir() const;
    bool onComputer() const;
    library::Entry entryOf(const QListWidgetItem *item) const;
    QImage pictureOf(const library::Entry &entry);
    QVector<Uid> layerTargets() const;
    void updateButtons();
    void goUp();
    void hover(QListWidgetItem *item);
    void step();
    void activate(QListWidgetItem *item);
    void fillMenu(QMenu *menu, const library::Entry &entry);
    void renamed(QListWidgetItem *item);
    void rename(const library::Entry &entry, const QString &name);
    void addCurrent();
    void newFolder();
    void useEntry(const library::Entry &entry);
    void editTags(const library::Entry &entry);
    void keep(const QString &what);
    void fillMore(QMenu *menu);
    void say(const QString &text);

    AppContext m_ctx;
    kit::Chips *m_groups = nullptr;
    QPointer<Document> m_doc;
    QString m_dir; // On the computer
    QString m_folder; // In the project
    QVector<library::Entry> m_entries;
    QHash<QString, QImage> m_pictures;
    kit::PanelBar *m_bar;
    kit::IconButton *m_add;
    kit::IconButton *m_favourites;
    kit::Chips *m_chips;
    QToolButton *m_path;
    QListWidget *m_list;
    QLabel *m_empty;
    QTimer m_moving;
    QTimer m_later;
    QListWidgetItem *m_hovered = nullptr;
    std::unique_ptr<Scene> m_movingScene;
    int m_movingFrame = 0;
};

} // namespace wp
