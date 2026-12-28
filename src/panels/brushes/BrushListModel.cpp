#include "panels/brushes/BrushListModel.h"

#include "app/Preferences.h"
#include "app/Theme.h"
#include "core/BrushLibrary.h"
#include "render/brush/BrushPreview.h"

#include <QCoreApplication>
#include <QMimeData>

namespace wp {

namespace {
    const char *kMime = "application/x-widerpro-brush-id";
    const char *kRecentKey = "brushes/recent";

    QStringList recentIds()
    {
        return Preferences::instance()->value(QLatin1String(kRecentKey)).toStringList();
    }

    QString shownName(const BrushPreset &p)
    {
        return p.builtin ? QCoreApplication::translate("wp::Brush", p.name.toUtf8().constData())
                         : p.name;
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
    auto *lib = BrushLibrary::instance();
    if (!m_filter.isEmpty()) {
        for (const BrushPreset *p : lib->allPresets())
            if (shownName(*p).contains(m_filter, Qt::CaseInsensitive))
                m_ids.push_back(p->id);
    } else if (m_group == recentGroup()) {
        for (const QString &id : recentIds())
            if (lib->preset(id))
                m_ids.push_back(id);
    } else {
        const auto presets = m_group == allGroup() ? lib->allPresets() : lib->presets(m_group);
        for (const BrushPreset *p : presets)
            m_ids.push_back(p->id);
    }
}

void BrushListModel::setFilter(const QString &text)
{
    if (text == m_filter)
        return;
    beginResetModel();
    m_filter = text;
    reload();
    endResetModel();
}

void BrushListModel::rememberUse(const QString &id)
{
    QStringList ids = recentIds();
    if (ids.value(0) == id)
        return;
    ids.removeAll(id);
    ids.prepend(id);
    while (ids.size() > 12)
        ids.removeLast();
    Preferences::instance()->setValue(QLatin1String(kRecentKey), ids);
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
    const bool mixed = !m_filter.isEmpty() || m_group.startsWith(QLatin1Char('*'));
    return rowOfId(BrushLibrary::instance()->currentPresetId(
        toolIdForGroup(m_group), mixed ? QString() : m_group));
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
        return shownName(*p);
    case Qt::ToolTipRole:
        return p->name;
    case IdRole:
        return id;
    case ModifiedRole:
        return lib->isModifiedBuiltin(id);
    case BuiltinRole:
        return p->builtin;
    case CurrentRole:
        // By the preset's own group: a mix has brushes and erasers.
        return lib->currentPresetId(toolIdForGroup(p->group), p->group) == id;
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
    if (!m_filter.isEmpty() || m_group.startsWith(QLatin1Char('*')))
        return false; // The order belongs to a group
    return BrushLibrary::instance()->movePreset(id, to);
}

} // namespace wp
