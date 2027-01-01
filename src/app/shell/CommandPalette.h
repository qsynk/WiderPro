#pragma once

#include <QFrame>
#include <QIcon>
#include <QString>
#include <QStringList>
#include <QVector>

class QLabel;
class QLineEdit;
class QListView;
class QStandardItemModel;

namespace wp {

// One row of the search: a command, a tool, a panel, a page, a setting, a
// brush, a layer or a recent file.
struct PaletteEntry {
    enum class Kind { Action, Tool, Panel, Page, Setting, Brush, Layer, File };

    QString key; // Unique and stable: "action:file.save", "tool:brush", "panel:colour", "page:draw"
    QString title; // Without "&" mnemonics
    QString category; // "File", "Tools", "Panels", "Pages"...
    QString shortcut; // Native text, may be empty
    Kind kind = Kind::Action;
    bool enabled = true;
    QIcon icon;
    int checked = -1; // A setting that switches right in the list: 0 or 1
    int uses = 0; // How often it was chosen; ranks it higher
};

// Splits a filter letter off the query: "b ink" is "ink" among brushes. Returns
// false when the query has no such letter.
bool paletteFilter(const QString &query, PaletteEntry::Kind *kind, QString *rest);

// Fuzzy match of `query` (one word) in `text`, case-insensitive. Returns a
// score (higher = better) or a negative number when the characters of the
// query do not appear in order. Word starts, consecutive runs and prefixes
// score higher.
double paletteFuzzyScore(const QString &query, const QString &text);

struct PaletteMatch {
    int index = -1; // Into the entry list
    double score = 0;
};

// Ranks `entries` for `query`. Every whitespace-separated word of the query
// must match the title or "category title". Empty query: recent entries first
// (most recent first), then everything alphabetical by category and title.
// Recent entries get a small boost for non-empty queries; disabled ones a
// small penalty. At most `limit` matches are returned.
QVector<PaletteMatch> rankPaletteEntries(const QVector<PaletteEntry> &entries,
    const QString &query, const QStringList &recentKeys, int limit = 60);

// Moves `key` to the front of the recent list (at most `maxCount` kept).
QStringList pushRecentKey(const QStringList &recent, const QString &key, int maxCount = 12);

// Popup with a search field and the ranked list (Ctrl+Shift+P).
class CommandPalette : public QFrame {
    Q_OBJECT

public:
    explicit CommandPalette(QWidget *parent = nullptr);

    void setEntries(const QVector<PaletteEntry> &entries, const QStringList &recentKeys);
    // Shows the palette centred at the top of `anchor` (the main window).
    void popup(QWidget *anchor);
    QString query() const;
    void setQuery(const QString &query);
    // Keys of the rows currently listed, best first (for tests).
    QStringList listedKeys() const;

signals:
    void entryActivated(const wp::PaletteEntry &entry);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
    void paintEvent(QPaintEvent *event) override;

private:
    void refresh();
    void activateCurrent();
    void moveSelection(int delta);

    void toggleSetting(int entry);
    int entryAt(int row) const; // Into m_entries, or -1 for a group title

    QLineEdit *m_edit;
    QLabel *m_hint;
    QListView *m_list;
    QStandardItemModel *m_model;
    QVector<PaletteEntry> m_entries;
    QVector<PaletteMatch> m_matches; // One per row; index -1 is a group title
    QStringList m_recent;
};

} // namespace wp
