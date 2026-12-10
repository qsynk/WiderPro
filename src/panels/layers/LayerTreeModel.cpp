#include "panels/layers/LayerTreeModel.h"

#include "render/Renderer.h"

#include <QElapsedTimer>
#include <QGuiApplication>
#include <QMimeData>
#include <QPainter>

#include <algorithm>
#include <functional>

namespace wp {

const char *const LayerTreeModel::kMimeType = "application/x-widerpro-layer";

LayerTreeModel::LayerTreeModel(Document *doc, QObject *parent)
    : QAbstractItemModel(parent)
    , m_doc(doc)
{
    m_root = std::make_unique<Node>();
    m_thumbTimer.setSingleShot(true);
    m_thumbTimer.setInterval(0);
    connect(&m_thumbTimer, &QTimer::timeout, this, &LayerTreeModel::processThumbnails);
    if (!m_doc)
        return;
    rebuild(true);
    connect(m_doc, &Document::layersChanged, this, [this]() {
        rebuild();
        emit visualChanged();
    });
    connect(m_doc, &Document::documentReset, this, [this]() {
        m_thumbs.clear();
        m_revision.clear();
        m_pending.clear();
        ++m_generation;
        rebuild(true);
    });
    connect(m_doc, &Document::layerChanged, this, [this](Uid uid) {
        invalidateThumb(uid);
        // Shy / name / type decide row membership under the filters.
        if (m_hideShy || isFiltered()) {
            const Layer *l = m_doc->layer(uid);
            const auto it = m_sig.constFind(uid);
            if (l && (it == m_sig.constEnd() || *it != sigOf(*l))) {
                rebuild();
                emit visualChanged();
                return;
            }
        }
        emitRowChanged(uid);
    });
    auto drawingTouched = [this](Uid uid) {
        invalidateThumb(uid);
        emitRowChanged(uid);
    };
    connect(m_doc, &Document::drawingChanged, this,
        [drawingTouched](Uid uid, const QString &) { drawingTouched(uid); });
    connect(m_doc, &Document::exposureChanged, this, drawingTouched);
    connect(m_doc, &Document::paletteChanged, this, [this]() {
        ++m_generation;
        emit visualChanged();
    });
    connect(m_doc, &Document::currentFrameChanged, this, [this]() { emit visualChanged(); });
    connect(m_doc, &Document::viewOptionsChanged, this, [this]() {
        rebuild();
        emit visualChanged();
    });
}

QString LayerTreeModel::sigOf(const Layer &l)
{
    return QStringLiteral("%1|%2|%3").arg(l.shy ? 1 : 0).arg(int(l.type)).arg(l.name);
}

// --- Filters ------------------------------------------------------------------------

void LayerTreeModel::setSearchText(const QString &text)
{
    if (text == m_search)
        return;
    m_search = text;
    rebuild();
}

void LayerTreeModel::setDrawingLayersOnly(bool on)
{
    if (on == m_drawingOnly)
        return;
    m_drawingOnly = on;
    rebuild();
}

bool LayerTreeModel::matchesSearch(const Layer *layer) const
{
    const QString s = m_search.trimmed();
    return s.isEmpty() || layer->name.contains(s, Qt::CaseInsensitive);
}

bool LayerTreeModel::collect(
    Layer *layer, Uid parentUid, bool ancestorMatched, std::vector<Entry> &out) const
{
    const size_t mark = out.size();
    const bool searching = !m_search.trimmed().isEmpty();
    const bool selfMatch = matchesSearch(layer);
    const bool matched = ancestorMatched || selfMatch;
    out.push_back({ layer, parentUid });
    bool anyChild = false;
    for (const auto &child : layer->children) {
        if (m_hideShy && child->shy)
            continue;
        if (collect(child.get(), layer->uid, searching && matched, out))
            anyChild = true;
    }
    bool keep = true;
    if (isFiltered()) {
        const bool typeOk = !m_drawingOnly || layer->isDrawingLayer();
        keep = (matched && typeOk) || anyChild;
    }
    if (!keep)
        out.resize(mark);
    return keep;
}

// --- Rebuild --------------------------------------------------------------------------

bool LayerTreeModel::rebuild(bool forceReset)
{
    std::vector<Entry> entries;
    Layer *root = m_doc ? m_doc->rootLayer() : nullptr;
    m_hideShy = m_doc && m_doc->viewOptions().hideShyLayers;
    if (root) {
        for (const auto &child : root->children) {
            if (m_hideShy && child->shy)
                continue;
            collect(child.get(), root->uid, false, entries);
        }
    }

    m_sig.clear();
    if (root && (m_hideShy || isFiltered())) {
        std::function<void(const Layer *)> walk = [&](const Layer *l) {
            for (const auto &c : l->children) {
                m_sig.insert(c->uid, sigOf(*c));
                walk(c.get());
            }
        };
        walk(root);
    }

    bool same = !forceReset && entries.size() == m_flat.size();
    if (same) {
        for (size_t i = 0; i < entries.size(); ++i) {
            const Node *n = m_flat[i];
            const Uid parentUid = n->parent ? n->parent->uid : 0;
            if (n->uid != entries[i].layer->uid || parentUid != entries[i].parentUid) {
                same = false;
                break;
            }
        }
    }

    if (same) {
        // Same structure: re-point the nodes (undo can recreate Layer objects)
        // and refresh the data.
        for (size_t i = 0; i < entries.size(); ++i)
            m_flat[i]->layer = entries[i].layer;
        emitChildrenChanged(m_root.get());
        return false;
    }

    beginResetModel();
    m_root = std::make_unique<Node>();
    m_root->uid = root ? root->uid : 0;
    m_flat.clear();
    m_byUid.clear();
    m_flat.reserve(entries.size());
    m_byUid.reserve(int(entries.size()));
    QHash<Uid, Node *> parents;
    if (root)
        parents.insert(root->uid, m_root.get());
    for (const Entry &e : entries) {
        Node *parent = parents.value(e.parentUid, m_root.get());
        auto node = std::make_unique<Node>();
        node->layer = e.layer;
        node->uid = e.layer->uid;
        node->parent = parent;
        node->row = int(parent->kids.size());
        Node *raw = node.get();
        parent->kids.push_back(std::move(node));
        m_flat.push_back(raw);
        m_byUid.insert(e.layer->uid, raw);
        parents.insert(e.layer->uid, raw);
    }
    endResetModel();
    return true;
}

void LayerTreeModel::emitChildrenChanged(Node *parent)
{
    if (parent->kids.empty())
        return;
    const QModelIndex pi = parent == m_root.get()
        ? QModelIndex()
        : createIndex(parent->row, 0, parent);
    emit dataChanged(index(0, 0, pi), index(int(parent->kids.size()) - 1, 0, pi));
    for (auto &k : parent->kids)
        emitChildrenChanged(k.get());
}

void LayerTreeModel::emitRowChanged(Uid uid)
{
    Node *n = m_byUid.value(uid, nullptr);
    if (!n)
        return;
    const QModelIndex i = createIndex(n->row, 0, n);
    emit dataChanged(i, i);
}

QVector<Layer *> LayerTreeModel::layersInDisplayOrder() const
{
    QVector<Layer *> out;
    out.reserve(int(m_flat.size()));
    for (const Node *n : m_flat)
        out.push_back(n->layer);
    return out;
}

Layer *LayerTreeModel::layerAt(const QModelIndex &index) const
{
    if (!index.isValid() || index.model() != this)
        return nullptr;
    return static_cast<Node *>(index.internalPointer())->layer;
}

QModelIndex LayerTreeModel::indexForUid(Uid uid) const
{
    Node *n = m_byUid.value(uid, nullptr);
    return n ? createIndex(n->row, 0, n) : QModelIndex();
}

// --- Model interface ------------------------------------------------------------------

QModelIndex LayerTreeModel::index(int row, int column, const QModelIndex &parent) const
{
    if (column != 0 || row < 0)
        return {};
    const Node *p = parent.isValid() ? static_cast<Node *>(parent.internalPointer()) : m_root.get();
    if (row >= int(p->kids.size()))
        return {};
    return createIndex(row, 0, p->kids[size_t(row)].get());
}

QModelIndex LayerTreeModel::parent(const QModelIndex &child) const
{
    if (!child.isValid())
        return {};
    const Node *n = static_cast<Node *>(child.internalPointer());
    if (!n->parent || n->parent == m_root.get())
        return {};
    return createIndex(n->parent->row, 0, n->parent);
}

int LayerTreeModel::rowCount(const QModelIndex &parent) const
{
    if (parent.isValid() && parent.column() != 0)
        return 0;
    const Node *p = parent.isValid() ? static_cast<Node *>(parent.internalPointer()) : m_root.get();
    return int(p->kids.size());
}

int LayerTreeModel::columnCount(const QModelIndex &) const
{
    return 1;
}

QVariant LayerTreeModel::data(const QModelIndex &index, int role) const
{
    const Layer *l = layerAt(index);
    if (!l)
        return {};
    switch (role) {
    case Qt::DisplayRole:
    case Qt::EditRole:
        return l->name;
    case Qt::ToolTipRole:
        return QStringLiteral("%1 (%2)").arg(l->name, layerTypeName(l->type));
    case UidRole:
        return qulonglong(l->uid);
    default:
        return {};
    }
}

bool LayerTreeModel::setData(const QModelIndex &index, const QVariant &value, int role)
{
    Layer *l = layerAt(index);
    if (!l || role != Qt::EditRole || !m_doc)
        return false;
    const QString name = value.toString().trimmed();
    if (name.isEmpty() || name == l->name)
        return false;
    m_doc->modifyLayer(l->uid, tr("Rename Layer"), [name](Layer &x) { x.name = name; });
    return true;
}

Qt::ItemFlags LayerTreeModel::flags(const QModelIndex &index) const
{
    if (!index.isValid())
        return Qt::ItemIsDropEnabled;
    return Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsEditable | Qt::ItemIsDragEnabled
        | Qt::ItemIsDropEnabled;
}

// --- Drag and drop --------------------------------------------------------------------

QStringList LayerTreeModel::mimeTypes() const
{
    return { QString::fromLatin1(kMimeType) };
}

QMimeData *LayerTreeModel::mimeData(const QModelIndexList &indexes) const
{
    if (indexes.isEmpty())
        return nullptr;
    const Layer *l = layerAt(indexes.first());
    if (!l)
        return nullptr;
    auto *m = new QMimeData;
    m->setData(QString::fromLatin1(kMimeType), QByteArray::number(qulonglong(l->uid)));
    return m;
}

bool LayerTreeModel::canDropMimeData(
    const QMimeData *data, Qt::DropAction action, int, int, const QModelIndex &) const
{
    return action == Qt::MoveAction && data && data->hasFormat(QString::fromLatin1(kMimeType));
}

bool LayerTreeModel::dropMimeData(
    const QMimeData *data, Qt::DropAction action, int row, int, const QModelIndex &parent)
{
    if (!canDropMimeData(data, action, row, 0, parent))
        return false;
    const Uid uid = data->data(QString::fromLatin1(kMimeType)).toULongLong();
    QModelIndex target = parent;
    int displayRow = row;
    // Dropped on a row that cannot hold children: place it just above that row.
    if (parent.isValid() && row < 0) {
        const Layer *p = layerAt(parent);
        if (p && !p->isContainer()) {
            target = this->parent(parent);
            displayRow = parent.row();
        } else {
            displayRow = 0;
        }
    }
    // Do the move after the view finished its drop handling (the move resets the model).
    QPointer<LayerTreeModel> self(this);
    QTimer::singleShot(0, this, [self, uid, target = QPersistentModelIndex(target), displayRow]() {
        if (self)
            self->moveLayerTo(uid, QModelIndex(target), displayRow);
    });
    // Returning false stops the view from also "removing" the dragged row.
    return false;
}

bool LayerTreeModel::moveLayerTo(Uid uid, const QModelIndex &parent, int displayRow)
{
    if (!m_doc)
        return false;
    Layer *l = m_doc->scene().findLayer(uid);
    if (!l || !l->parent)
        return false;
    const Node *pn = parent.isValid() ? static_cast<Node *>(parent.internalPointer()) : m_root.get();
    Layer *newParent = pn == m_root.get() ? m_doc->rootLayer() : pn->layer;
    if (!newParent || !newParent->isContainer() || newParent == l || l->isAncestorOf(newParent))
        return false;
    // Display row -> index among the real children.
    int idx;
    const int shown = int(pn->kids.size());
    if (displayRow < 0 || displayRow >= shown)
        idx = shown == 0 ? int(newParent->children.size())
                         : pn->kids.back()->layer->indexInParent() + 1;
    else
        idx = pn->kids[size_t(displayRow)]->layer->indexInParent();
    if (newParent == l->parent) {
        const int cur = l->indexInParent();
        if (cur < idx)
            --idx;
        if (idx == cur)
            return false;
    }
    m_doc->moveLayer(uid, newParent->uid, idx);
    if (newParent != m_doc->rootLayer() && !newParent->expanded)
        m_doc->setLayerExpanded(newParent->uid, true);
    return true;
}

// --- Thumbnails -----------------------------------------------------------------------

void LayerTreeModel::invalidateThumb(Uid uid)
{
    ++m_revision[uid];
}

QPixmap LayerTreeModel::thumbnail(const Layer *layer)
{
    if (!layer || !layer->isDrawingLayer() || !m_doc)
        return {};
    const QString drawing = layer->drawingNameAt(m_doc->currentFrame());
    Thumb &t = m_thumbs[layer->uid];
    const bool fresh = t.valid && t.drawing == drawing && t.revision == revisionOf(layer->uid)
        && t.generation == m_generation;
    if (!fresh && !m_pending.contains(layer->uid)) {
        m_pending.push_back(layer->uid);
        m_thumbTimer.start();
    }
    return t.pixmap; // May be stale or null until the new one is rendered
}

void LayerTreeModel::renderPendingThumbnails()
{
    while (!m_pending.isEmpty()) {
        const Uid uid = m_pending.takeLast();
        if (Node *n = m_byUid.value(uid, nullptr))
            renderThumb(n);
    }
}

void LayerTreeModel::processThumbnails()
{
    // Most recently requested first (those are on screen); a few per event
    // loop pass so scrolling and typing stay responsive.
    QElapsedTimer timer;
    timer.start();
    while (!m_pending.isEmpty() && timer.elapsed() < 8) {
        const Uid uid = m_pending.takeLast();
        if (Node *n = m_byUid.value(uid, nullptr)) {
            renderThumb(n);
            const QModelIndex i = createIndex(n->row, 0, n);
            emit dataChanged(i, i, { Qt::DecorationRole });
        }
    }
    if (!m_pending.isEmpty())
        m_thumbTimer.start();
}

void LayerTreeModel::renderThumb(Node *node)
{
    const Layer *layer = node->layer;
    if (!layer || !m_doc)
        return;
    if (m_thumbs.size() > 4000)
        m_thumbs.clear();
    Thumb &t = m_thumbs[layer->uid];
    t.drawing = layer->drawingNameAt(m_doc->currentFrame());
    t.revision = revisionOf(layer->uid);
    t.generation = m_generation;
    t.valid = true;
    ++m_rendered;
    const Drawing *d = t.drawing.isEmpty() ? nullptr : layer->findDrawing(t.drawing);
    t.empty = !d;
    const double dpr = std::max(1.0, qGuiApp ? qGuiApp->devicePixelRatio() : 1.0);
    const QSize size(int(kThumbWidth * dpr), int(kThumbHeight * dpr));
    QImage img(size, QImage::Format_ARGB32_Premultiplied);
    img.setDevicePixelRatio(dpr);
    img.fill(d ? QColor(250, 250, 248) : QColor(0, 0, 0, 0));
    if (d) {
        QRectF b = d->bounds();
        for (const auto &[uid, art] : d->subArt)
            b = b.united(art.bounds());
        if (!b.isEmpty()) {
            b.adjust(-4, -4, 4, 4);
            const double s = std::min(kThumbWidth / b.width(), kThumbHeight / b.height());
            QPainter p(&img);
            p.setRenderHint(QPainter::Antialiasing, true);
            p.translate(kThumbWidth / 2.0, kThumbHeight / 2.0);
            p.scale(s, s);
            p.translate(-b.center());
            Renderer::drawCel(p, *layer, *d, m_doc->scene().palettes, DrawingStyle {});
        }
    }
    t.pixmap = QPixmap::fromImage(img);
}

} // namespace wp
