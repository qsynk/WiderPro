#pragma once

#include <QDialog>
#include <QKeySequence>

class QLineEdit;
class QListWidget;
class QStackedWidget;

namespace wp {

class ShortcutsPage;

// Preferences: changes apply immediately; each page has "Reset Defaults".
class PreferencesDialog : public QDialog {
    Q_OBJECT

public:
    enum Page { General, PenTablet, SceneDefaults, OnionSkin, Export, Shortcuts, Performance, PageCount };

    explicit PreferencesDialog(QWidget *parent = nullptr);
    void showPage(Page page);
    Page currentPage() const;
    // Searches all settings: hits are marked, pages without one are dimmed.
    void search(const QString &query);
    bool pageHasHits(Page page) const;
    // Opens at the setting with this id and marks it.
    void showSetting(const QString &id);
    // Opens the shortcuts waiting for the new key of this command.
    void recordShortcut(const QString &commandId);

    // Keyboard shortcut editing (also used by the tests).
    // Returns false (and changes nothing) when `seq` is used by another command and
    // `reassign` is false. With `reassign`, the other command loses the shortcut.
    static bool assignShortcut(const QString &id, const QKeySequence &seq, bool reassign);
    static bool exportShortcuts(const QString &path);
    // Returns the number of shortcuts applied, or -1 if the file is unreadable.
    static int importShortcuts(const QString &path);

    static QString detectFfmpeg();

private:
    QWidget *buildPage(Page page);
    void resetPage(Page page);
    void replacePage(Page page);
    QWidget *buildSettings(Page page);
    QWidget *buildShortcuts();
    QWidget *buildPerformance();

    void applySearch(bool jump);


    QListWidget *m_list = nullptr;
    QStackedWidget *m_stack = nullptr;
    QLineEdit *m_search = nullptr;
    ShortcutsPage *m_shortcuts = nullptr;
};

} // namespace wp
