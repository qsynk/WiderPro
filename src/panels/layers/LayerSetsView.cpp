#include "panels/layers/LayerSetsView.h"

#include "app/CommandRegistry.h"
#include "app/LayerSets.h"
#include "app/Theme.h"
#include "widgets/kit/Panel.h"

#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QVBoxLayout>

#include <algorithm>

namespace wp {

LayerSetsView::LayerSetsView(const AppContext &ctx, QWidget *parent)
    : QWidget(parent)
    , m_ctx(ctx)
    , m_doc(ctx.doc)
{
    auto *v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(kit::px(4));

    auto *bar = new kit::PanelBar(this);
    bar->add(QStringLiteral("actions/add"),
        tr("Save set\nKeeps which layers are seen, and their opacity."), [this]() {
            if (m_doc)
                layersets::save(*m_doc, {});
        });
    bar->addRight(QStringLiteral("actions/export"),
        tr("Export pictures\nOne picture of this frame for each set."), [this]() {
            for (const CommandInfo &c : CommandRegistry::commands()) {
                if (c.id == QLatin1String("layer.exportSets") && (!c.enabled || c.enabled(m_ctx)))
                    c.run(m_ctx);
            }
        });
    v->addWidget(bar);

    m_empty = new QLabel(tr("No sets yet. Show the layers you want, then press +."), this);
    m_empty->setProperty("dim", true);
    m_empty->setWordWrap(true);
    m_empty->setContentsMargins(kit::px(6), kit::px(4), kit::px(6), kit::px(4));
    v->addWidget(m_empty);

    m_list = new QListWidget(this);
    kit::makeFlat(m_list);
    m_list->setItemDelegate(new kit::RowDelegate(m_list));
    m_list->setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed);
    m_list->setContextMenuPolicy(Qt::CustomContextMenu);
    m_list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    v->addWidget(m_list);

    connect(m_list, &QListWidget::itemClicked, this, [this](QListWidgetItem *item) {
        if (m_doc)
            layersets::show(*m_doc, m_list->row(item));
    });
    connect(m_list, &QListWidget::itemChanged, this, [this](QListWidgetItem *item) {
        if (m_doc && !m_updating) {
            layersets::rename(*m_doc, m_list->row(item), item->text());
            refresh(); // An empty name is not kept
        }
    });
    connect(m_list, &QWidget::customContextMenuRequested, this, &LayerSetsView::showMenu);
    if (m_doc) {
        connect(m_doc, &Document::layerSetsChanged, this, &LayerSetsView::refresh);
        connect(m_doc, &Document::layerChanged, this, &LayerSetsView::refresh);
        connect(m_doc, &Document::layersChanged, this, &LayerSetsView::refresh);
        connect(m_doc, &Document::documentReset, this, &LayerSetsView::refresh);
    }
    refresh();
}

void LayerSetsView::refresh()
{
    if (!m_doc)
        return;
    m_updating = true;
    const auto &sets = m_doc->scene().layerSets;
    while (m_list->count() > sets.size())
        delete m_list->takeItem(m_list->count() - 1);
    while (m_list->count() < sets.size()) {
        auto *item = new QListWidgetItem(m_list);
        item->setFlags(item->flags() | Qt::ItemIsEditable);
    }
    int shown = -1;
    for (int i = 0; i < sets.size(); ++i) {
        QListWidgetItem *item = m_list->item(i);
        item->setText(sets[i].name);
        // The set the layers look like now is marked.
        if (shown < 0 && layersets::isShown(*m_doc, i))
            shown = i;
    }
    m_list->setCurrentRow(shown);
    if (shown < 0)
        m_list->clearSelection();
    m_empty->setVisible(sets.isEmpty());
    m_list->setVisible(!sets.isEmpty());
    m_list->setFixedHeight(std::min(int(sets.size()), 10) * kit::rowHeight() + kit::px(4));
    m_updating = false;
}

void LayerSetsView::showMenu(const QPoint &pos)
{
    const int row = m_list->row(m_list->itemAt(pos));
    if (row < 0 || !m_doc)
        return;
    auto *menu = new QMenu(this);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    connect(menu->addAction(tr("Show")), &QAction::triggered, this,
        [this, row]() { layersets::show(*m_doc, row); });
    connect(menu->addAction(tr("Update to the Layers as They Are")), &QAction::triggered, this,
        [this, row]() { layersets::update(*m_doc, row); });
    connect(menu->addAction(tr("Rename")), &QAction::triggered, this,
        [this, row]() { m_list->editItem(m_list->item(row)); });
    connect(menu->addAction(tr("Delete")), &QAction::triggered, this,
        [this, row]() { layersets::remove(*m_doc, row); });
    menu->popup(m_list->viewport()->mapToGlobal(pos));
}

} // namespace wp
