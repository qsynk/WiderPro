#pragma once

#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QVector>

class QSettings;

namespace wp {

class PanelHost;

// A workspace: which panels are where while the user draws, animates, paints...
struct PageDef {
    QString id; // "draw"
    QString title; // Translated
    QJsonObject layout; // For PanelHost::applyLayout
};

// Switching a workspace saves the layout that is left and shows the target's,
// or its built-in one when nothing was saved. Unknown panels are ignored.
class PageManager : public QObject {
    Q_OBJECT

public:
    // `storage` keeps the layouts; it must outlive the manager.
    PageManager(PanelHost *host, QSettings *storage, QObject *parent = nullptr);

    static QVector<PageDef> builtinPages();
    static QString defaultPageId() { return QStringLiteral("draw"); }
    const QVector<PageDef> &pages() const { return m_pages; }
    const PageDef *page(const QString &id) const;
    QString currentPage() const { return m_current; }

    // Saves the current page, then shows `id`. Nothing happens for unknown ids
    // or when `id` is already current.
    void switchTo(const QString &id);
    // First activation at start-up: saves nothing first.
    void activate(const QString &id);
    void saveCurrent();
    // Forgets the saved layout and shows the built-in one.
    void resetPage(const QString &id);
    bool hasSavedLayout(const QString &id) const;

    // The user's own workspaces. Built-in ones can be copied, not changed in
    // name or deleted.
    bool isOwn(const QString &id) const { return id.startsWith(QLatin1String("own-")); }
    // A new workspace with the layout of `from` (empty: what is on screen),
    // and goes there. Returns its id.
    QString addPage(const QString &title, const QString &from = {});
    bool renamePage(const QString &id, const QString &title);
    bool removePage(const QString &id);
    // Swaps the left and right columns of what is on screen.
    void mirror();
    QByteArray exportPage(const QString &id) const;
    // Adds the workspace from such a file and goes there; empty if it is none.
    QString importPage(const QByteArray &data);
    // Shows a workspace without going there; endPreview puts things back.
    void preview(const QString &id);
    void endPreview();
    // The list of workspaces with everything that can be done with them.
    void showMenu(const QPoint &global, QWidget *parent);

    static QString storedCurrentPage(const QSettings &storage);

signals:
    void pageChanged(const QString &id);
    void pagesChanged(); // One was added, renamed or deleted
    void saveRequested(); // From the menu
    void resetRequested();

private:
    static QString key(const QString &id);
    QJsonObject layoutOf(const QString &id) const; // Saved or built-in
    void storeOwn();
    QString insertOwn(const QString &title, const QJsonObject &layout);

    PanelHost *m_host;
    QSettings *m_storage;
    QVector<PageDef> m_pages;
    QString m_current;
    QJsonObject m_beforePreview;
    bool m_previewing = false;
};

} // namespace wp
