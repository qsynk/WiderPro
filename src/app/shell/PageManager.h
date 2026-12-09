#pragma once

#include <QByteArray>
#include <QHash>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVector>

class QDockWidget;
class QMainWindow;
class QSettings;

namespace wp {

// A task page of the top bar: which panels are visible and (once the user
// changed or saved it) the dock layout.
struct PageDef {
    QString id; // "draw"
    QString title; // Translated
    QStringList panels; // Visible panel ids, in raise order (first = on top of its tab group)
    QStringList leftPanels; // Panels docked to the left (and large) on this page
};

// Stores per page the visible panels and the QMainWindow state. Switching
// pages saves the layout of the page being left and restores the target's, or
// applies the built-in default when nothing was saved. Panel ids that are not
// registered (yet) are ignored.
class PageManager : public QObject {
    Q_OBJECT

public:
    // `docks` maps panel id to its dock (owned by the window). `storage` is the
    // settings the layouts are saved in; it must outlive the manager.
    PageManager(QMainWindow *window, const QHash<QString, QDockWidget *> *docks,
        QSettings *storage, QObject *parent = nullptr);

    static QVector<PageDef> builtinPages();
    static QString defaultPageId() { return QStringLiteral("draw"); }
    const QVector<PageDef> &pages() const { return m_pages; }
    const PageDef *page(const QString &id) const;

    QString currentPage() const { return m_current; }
    // Layout used for pages without a saved layout (the window's initial state).
    void setBaseState(const QByteArray &state) { m_base = state; }

    // Saves the current page, then shows `id`. No-op for unknown ids or when
    // `id` is already current.
    void switchTo(const QString &id);
    // First activation at start-up: shows `id` without saving anything first.
    void activate(const QString &id);
    void saveCurrent(); // Window > Pages > Save Page Layout
    // Forgets the saved layout of the page and shows its built-in default.
    void resetPage(const QString &id);
    bool hasSavedLayout(const QString &id) const;
    // Panels currently shown (explicitly not hidden), by id.
    QStringList visiblePanels() const;

    static QString storedCurrentPage(const QSettings &storage);

signals:
    void pageChanged(const QString &id);

private:
    void applyDefault(const PageDef &page);
    void applySaved(const PageDef &page);
    void writeLayout(const QString &id);
    QString key(const QString &id, const char *field) const;

    QMainWindow *m_window;
    const QHash<QString, QDockWidget *> *m_docks;
    QSettings *m_storage;
    QVector<PageDef> m_pages;
    QString m_current;
    QByteArray m_base;
};

} // namespace wp
