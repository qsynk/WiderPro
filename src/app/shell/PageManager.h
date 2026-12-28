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

    static QString storedCurrentPage(const QSettings &storage);

signals:
    void pageChanged(const QString &id);

private:
    static QString key(const QString &id);

    PanelHost *m_host;
    QSettings *m_storage;
    QVector<PageDef> m_pages;
    QString m_current;
};

} // namespace wp
