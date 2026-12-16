#include "panels/brushes/BrushListModel.h"

#include "app/Theme.h"
#include "core/BrushLibrary.h"
#include "render/brush/BrushPreview.h"

#include <QJsonDocument>
#include <QCoreApplication>
#include <QMimeData>

namespace wp {

namespace {
    const char *kMime = "application/x-widerpro-brush-id";

    uint settingsHash(const BrushPreset &p)
    {
        return qHash(QJsonDocument(p.toJson()).toJson(QJsonDocument::Compact), 0x5eed);
    }
} // namespace

BrushListModel::BrushListModel(QObject *parent)
    : QAbstractListModel(parent)
{
    auto *lib = BrushLibrary::instance();
    connect(lib, &BrushLibrary::presetsChanged, this, [this] {
        beginResetModel();
        m_cache.clear();
        reload();
        endResetModel();
    });
    connect(lib, &BrushLibrary::presetChanged, this, [this](const QString &id) {
        m_cache.remove(id);
        const int row = rowOfId(id);
        if (row >= 0)
            emit dataChanged(index(row), index(row));
    });
    connect(lib, &BrushLibrary::currentPresetChanged, this, [this] {
        if (!m_ids.isEmpty())
            emit dataChanged(index(0), index(int(m_ids.size()) - 1), { CurrentRole });
    });
    connect(ThemeNotifier::instance(), &ThemeNotifier::themeChanged, this, [this] {
        m_cache.clear();
        if (!m_ids.isEmpty())
            emit dataChanged(index(0), index(int(m_ids.size()) - 1));
    });
}

QString BrushListModel::toolIdForGroup(const QString &group)
{
    return group == QLatin1String(brushgroup::Eraser) ? QStringLiteral("eraser")
                                                      : QStringLiteral("brush");
}

void BrushListModel::reload()
{
    m_ids.clear();
    for (const BrushPreset *p : BrushLibrary::instance()->presets(m_group))
        m_ids.push_back(p->id);
}

void BrushListModel::setGroup(const QString &group)
{
    beginResetModel();
    m_group = group;
    reload();
    endResetModel();
}

void BrushListModel::setPreviewSize(const QSize &logicalSize, qreal dpr)
{
    if (logicalSize == m_size && dpr == m_dpr)
        return;
    m_size = logicalSize;
    m_dpr = dpr;
    if (!m_ids.isEmpty())
        emit dataChanged(index(0), index(int(m_ids.size()) - 1));
}

QString BrushListModel::idAt(int row) const
{
    return row >= 0 && row < m_ids.size() ? m_ids[row] : QString();
}

int BrushListModel::rowOfId(const QString &id) const
{
    return int(m_ids.indexOf(id));
}

int BrushListModel::currentRow() const
{
    return rowOfId(BrushLibrary::instance()->currentPresetId(
        toolIdForGroup(m_group), m_group));
}

QPixmap BrushListModel::preview(int row) const
{
    if (row < 0 || row >= m_ids.size())
        return {};
    const QString &id = m_ids[row];
    const BrushPreset *p = BrushLibrary::instance()->preset(id);
    if (!p)
        return {};
    const QString theme = Theme::current();
    auto it = m_cache.find(id);
    if (it != m_cache.end() && it->size == m_size && it->dpr == m_dpr && it->theme == theme)
        return it->pixmap;
    Entry e;
    e.size = m_size;
    e.dpr = m_dpr;
    e.theme = theme;
    e.settingsHash = settingsHash(*p);
    QImage img = renderBrushPreview(*p, m_size, Theme::colors().text, m_dpr);
    img.setDevicePixelRatio(m_dpr);
    e.pixmap = QPixmap::fromImage(img);
    ++m_renders;
    m_cache.insert(id, e);
    return e.pixmap;
}

int BrushListModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(m_ids.size());
}

QVariant BrushListModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= m_ids.size())
        return {};
    const QString &id = m_ids[index.row()];
    auto *lib = BrushLibrary::instance();
    const BrushPreset *p = lib->preset(id);
    if (!p)
        return {};
    switch (role) {
    case Qt::DisplayRole:
        return p->builtin ? QCoreApplication::translate("wp::Brush", p->name.toUtf8().constData())
                          : p->name;
    case Qt::ToolTipRole:
        return p->name;
    case IdRole:
        return id;
    case ModifiedRole:
        return lib->isModifiedBuiltin(id);
    case BuiltinRole:
        return p->builtin;
    case CurrentRole:
        return lib->currentPresetId(toolIdForGroup(m_group), m_group) == id;
    case PreviewRole:
        return preview(index.row());
    default:
        return {};
    }
}

Qt::ItemFlags BrushListModel::flags(const QModelIndex &index) const
{
    if (!index.isValid())
        return Qt::ItemIsDropEnabled;
    return Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsDragEnabled
        | Qt::ItemIsDropEnabled;
}

QStringList BrushListModel::mimeTypes() const
{
    return { QString::fromLatin1(kMime) };
}

QMimeData *BrushListModel::mimeData(const QModelIndexList &indexes) const
{
    if (indexes.isEmpty())
        return nullptr;
    auto *m = new QMimeData;
    m->setData(QString::fromLatin1(kMime), idAt(indexes.first().row()).toUtf8());
    return m;
}

bool BrushListModel::dropMimeData(
    const QMimeData *data, Qt::DropAction, int row, int, const QModelIndex &parent)
{
    if (!data || !data->hasFormat(QString::fromLatin1(kMime)))
        return false;
    const QString id = QString::fromUtf8(data->data(QString::fromLatin1(kMime)));
    const int from = rowOfId(id);
    if (from < 0)
        return false;
    if (row < 0)
        row = parent.isValid() ? parent.row() : int(m_ids.size());
    const int to = row > from ? row - 1 : row;
    if (to == from)
        return true;
    return BrushLibrary::instance()->movePreset(id, to);
}

} // namespace wp
