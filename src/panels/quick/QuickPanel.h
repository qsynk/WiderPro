#pragma once

#include <QStringList>
#include <QWidget>

class QGridLayout;
class QLabel;

namespace wp {

// The commands and tools the artist chose, as a grid of their own (roadmap
// G76). The list is a preference ("interface/favourites", ids with commas).
class QuickPanel : public QWidget {
    Q_OBJECT

public:
    explicit QuickPanel(QWidget *parent = nullptr);

    static QStringList favourites();
    static void setFavourites(const QStringList &ids);

    // The list of everything there is, to pick from (with a search field).
    void openChooser();

protected:
    void resizeEvent(QResizeEvent *event) override;

private:
    void rebuild();
    void arrange();

    QWidget *m_grid;
    QGridLayout *m_cells;
    QLabel *m_empty;
    QStringList m_shown;
    QVector<QWidget *> m_built; // The cells, in order
    int m_columns = 0;
};

} // namespace wp
