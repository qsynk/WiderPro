#pragma once

#include <QDialog>
#include <QKeySequence>

class QComboBox;
class QLineEdit;
class QKeySequenceEdit;
class QListWidget;
class QStackedWidget;
class QTableWidget;

namespace wp {

// Preferences: changes apply immediately; each page has "Reset Defaults".
class PreferencesDialog : public QDialog {
    Q_OBJECT

public:
    enum Page { General, PenTablet, SceneDefaults, OnionSkin, Export, Shortcuts, Performance, PageCount };

    explicit PreferencesDialog(QWidget *parent = nullptr);
    void showPage(Page page);
    Page currentPage() const;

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
    QWidget *buildGeneral();
    QWidget *buildPen();
    QWidget *buildSceneDefaults();
    QWidget *buildOnion();
    QWidget *buildExport();
    QWidget *buildShortcuts();
    QWidget *buildPerformance();

    void fillShortcutTable();
    void filterShortcuts(const QString &text);
    QString selectedCommandId() const;
    void assignFromEditor();
    void refreshShortcutCell(const QString &id);

    QListWidget *m_list = nullptr;
    QStackedWidget *m_stack = nullptr;
    QTableWidget *m_table = nullptr;
    QKeySequenceEdit *m_keyEdit = nullptr;
    bool m_loading = false;
};

} // namespace wp
