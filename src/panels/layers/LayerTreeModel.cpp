#include "panels/layers/LayerTreeModel.h"

#include "panels/layers/InstanceThumbnail.h"

#include "canvas/CanvasView.h"
#include "render/Renderer.h"
#include "tools/inkpaint/FillOps.h"

#include <QTimer>
#include <QCoreApplication>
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
    m_pool.setMaxThreadCount(2);
    m_pool.setThreadPriority(QThread::LowPriority);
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

LayerTreeModel::~LayerTreeModel()
{
    m_pool.clear();
    m_pool.waitForDone(); // The workers post their pictures to this object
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
    QByteArray uids;
    for (const QModelIndex &i : indexes) {
        if (const Layer *l = layerAt(i)) {
            if (!uids.isEmpty())
                uids += ',';
            uids += QByteArray::number(qulonglong(l->uid));
        }
    }
    if (uids.isEmpty())
        return nullptr;
    auto *m = new QMimeData;
    m->setData(QString::fromLatin1(kMimeType), uids);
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
    const Uid uid
        = data->data(QString::fromLatin1(kMimeType)).split(',').value(0).toULongLong();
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

void LayerTreeModel::setThumbnailSize(const QSize &size)
{
    if (size == m_thumbSize)
        return;
    m_thumbSize = size;
    m_thumbs.clear();
    m_pending.clear();
    ++m_generation;
    emit visualChanged();
}

void LayerTreeModel::invalidateThumb(Uid uid)
{
    ++m_revision[uid];
}

QPixmap LayerTreeModel::thumbnail(const Layer *layer)
{
    if (!layer || !m_doc || (!layer->isDrawingLayer() && layer->type != LayerType::Instance))
        return {};
    const QString drawing = thumbnailName(m_doc->scene(), *layer, m_doc->currentFrame());
    Thumb &t = m_thumbs[layer->uid];
    const bool fresh = t.valid && t.drawing == drawing && t.revision == revisionOf(layer->uid)
        && t.generation == m_generation;
    if (!fresh && !m_busy.contains(layer->uid) && !m_pending.contains(layer->uid)) {
        m_pending.push_back(layer->uid);
        m_thumbTimer.start();
    }
    return t.pixmap; // May be stale or null until the new one is drawn
}

void LayerTreeModel::renderPendingThumbnails()
{
    while (!m_pending.isEmpty() || !m_busy.isEmpty()) {
        processThumbnails();
        m_pool.waitForDone();
        QCoreApplication::sendPostedEvents(this, QEvent::MetaCall);
    }
}

void LayerTreeModel::processThumbnails()
{
    // Most recently asked for first: those are on screen. Only as many as the
    // workers can take, so rows that scroll away can still be dropped.
    // Not while one draws or moves the view: a worker would share the picture
    // under the pen, which then had to copy all of it at its next dab.
    if (CanvasView::anyBusy()) {
        QTimer::singleShot(150, this, &LayerTreeModel::processThumbnails);
        return;
    }
    while (!m_pending.isEmpty() && m_busy.size() < m_pool.maxThreadCount()) {
        const Uid uid = m_pending.takeLast();
        if (Node *n = m_byUid.value(uid, nullptr))
            renderThumb(n);
    }
}

void LayerTreeModel::renderThumb(Node *node)
{
    const Layer *layer = node->layer;
    if (!layer || !m_doc)
        return;
    if (m_thumbs.size() > 4000)
        m_thumbs.clear();
    Thumb stamp;
    stamp.drawing = thumbnailName(m_doc->scene(), *layer, m_doc->currentFrame());
    stamp.revision = revisionOf(layer->uid);
    stamp.generation = m_generation;
    stamp.valid = true;
    ++m_rendered;
    const Drawing *d = stamp.drawing.isEmpty() ? nullptr : layer->findDrawing(stamp.drawing);
    stamp.empty = !d;
    const double dpr = std::max(1.0, qGuiApp ? qGuiApp->devicePixelRatio() : 1.0);
    const QSize size = m_thumbSize * dpr;
    const Uid uid = layer->uid;
    if (layer->type == LayerType::Instance) {
        // Small, so drawn here: the symbol is not copied for a worker.
        stamp.empty = false;
        QImage image = instanceThumbnail(
            m_doc->scene(), *layer, m_doc->currentFrame(), size, QColor(250, 250, 248));
        image.setDevicePixelRatio(dpr);
        storeThumb(uid, stamp, image);
        return;
    }
    if (!d) {
        QImage blank(size, QImage::Format_ARGB32_Premultiplied);
        blank.fill(Qt::transparent);
        blank.setDevicePixelRatio(dpr);
        storeThumb(uid, stamp, blank);
        return;
    }
    // The worker gets copies of its own: artwork is shared until changed.
    struct Job {
        std::unique_ptr<Layer> layer;
        Drawing drawing;
        PaletteList palettes;
    };
    auto job = std::make_shared<Job>();
    job->layer = std::make_unique<Layer>(LayerType::Drawing, layer->name);
    job->layer->subLayers = layer->subLayers;
    job->layer->artMode = layer->artMode;
    job->layer->monochrome = layer->monochrome;
    job->drawing = *d;
    fillops::detachDrawingPaths(job->drawing);
    job->palettes = m_doc->scene().palettes;
    m_busy.insert(uid);
    m_pool.start([this, job, stamp, uid, size, dpr]() {
        QImage image = Renderer::renderThumbnail(
            *job->layer, job->drawing, job->palettes, size, QColor(250, 250, 248));
        image.setDevicePixelRatio(dpr);
        QMetaObject::invokeMethod(
            this, [this, uid, stamp, image]() { storeThumb(uid, stamp, image); },
            Qt::QueuedConnection);
    });
}

void LayerTreeModel::storeThumb(Uid uid, const Thumb &stamp, const QImage &image)
{
    m_busy.remove(uid);
    if (stamp.generation == m_generation) {
        Thumb &t = m_thumbs[uid];
        t = stamp;
        t.pixmap = QPixmap::fromImage(image);
        if (Node *n = m_byUid.value(uid, nullptr)) {
            const QModelIndex i = createIndex(n->row, 0, n);
            emit dataChanged(i, i, { Qt::DecorationRole });
        }
    }
    if (!m_pending.isEmpty())
        m_thumbTimer.start();
}

} // namespace wp
