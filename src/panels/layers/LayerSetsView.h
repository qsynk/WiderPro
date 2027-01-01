#pragma once

#include "panels/PanelRegistry.h"

#include <QPointer>
#include <QWidget>

class QLabel;
class QListWidget;
class QListWidgetItem;

namespace wp {

class Document;

// The list of layer sets, on a card: a click shows a set, a double click
// renames it, a right click has the rest.
class LayerSetsView : public QWidget {
    Q_OBJECT

public:
    explicit LayerSetsView(const AppContext &ctx, QWidget *parent = nullptr);

    QListWidget *list() const { return m_list; }

private:
    void refresh();
    void showMenu(const QPoint &pos);

    AppContext m_ctx;
    QPointer<Document> m_doc;
    QListWidget *m_list = nullptr;
    QLabel *m_empty = nullptr;
    bool m_updating = false;
};

} // namespace wp
