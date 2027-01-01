#pragma once

#include "panels/PanelRegistry.h"

#include <QAbstractListModel>
#include <QPointer>
#include <QTimer>
#include <QWidget>

#include <utility>

class QListView;
class QPlainTextEdit;

namespace wp {

class PageThumbnails;

namespace kit {
    class Card;
    class IconButton;
    class PanelBar;
    class SliderBar;
    class SliderBar;
    class SliderBar;
}

// What one of the pages of this kind of project is called: "Part", "Slide", "Page".
QString pagesTitle(const Document *doc);

// The names of the pages, in order.
class PageListModel : public QAbstractListModel {
    Q_OBJECT
public:
    explicit PageListModel(Document *doc, QObject *parent = nullptr);
    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    Qt::ItemFlags flags(const QModelIndex &index) const override;
    Qt::DropActions supportedDropActions() const override { return Qt::MoveAction; }
    const QStringList &names() const { return m_names; }
    // Reads the names again; true when the list itself changed.
    bool refresh();

private:
    Document *m_doc;
    QStringList m_names;
};

// All pages of the project as small pictures: go there, rename, reorder, add
// and delete them.
class PagesPanel : public QWidget {
    Q_OBJECT
public:
    explicit PagesPanel(const AppContext &ctx, QWidget *parent = nullptr);

    // What the buttons and the menu do (also for tests). Rows are page numbers.
    QVector<int> chosen() const; // In order; the edited one when none is chosen
    void goTo(int row);
    void addAfter(int row); // -1: in front
    void duplicate(const QVector<int> &rows);
    void remove(const QVector<int> &rows);
    void moveRows(const QVector<int> &rows, int before); // `before` in 0..count
    void rename(int row);
    void setHeights(const QVector<int> &rows, int height);
    void showHeightCard(const QVector<int> &rows);

    QListView *view() const { return m_view; }
    PageThumbnails *thumbnails() const { return m_thumbs; }
    std::pair<int, int> inView() const { return m_inView; }
    QPlainTextEdit *notes() const { return m_notes; }

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
    void showEvent(QShowEvent *event) override;

private:
    void refresh();
    void follow(); // What of the strip is in view
    void showMenu(const QPoint &at);
    void readNotes();
    void selectRow(int row);

    AppContext m_ctx;
    Document *m_doc;
    PageListModel *m_model;
    PageThumbnails *m_thumbs;
    QListView *m_view;
    kit::PanelBar *m_bar;
    kit::IconButton *m_add, *m_duplicate, *m_delete;
    QWidget *m_notesBox;
    QPlainTextEdit *m_notes;
    kit::SliderBar *m_seconds;
    QPointer<kit::Card> m_card;
    QTimer m_redraw;
    std::pair<int, int> m_inView { -1, -1 };
    bool m_readingNotes = false;
    bool m_switching = false;
};

} // namespace wp
