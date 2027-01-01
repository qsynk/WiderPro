#include "panels/brushes/BrushListModel.h"

#include "app/Preferences.h"
#include "app/Theme.h"
#include "core/BrushLibrary.h"
#include "render/brush/BrushPreview.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QJsonDocument>
#include <QMimeData>
#include <QPointer>
#include <QSaveFile>
#include <QStandardPaths>

namespace wp {

namespace {
    const char *kMime = "application/x-widerpro-brush-id";
    const char *kRecentKey = "brushes/recent";
    const char *kFavouriteKey = "brushes/favourites";
    constexpr int kMostCached = 800; // Preview files

    // Everything the picture depends on, as a file name.
    QString previewKey(const BrushPreset &p, const QSize &size, qreal dpr, const QColor &color)
    {
        QCryptographicHash hash(QCryptographicHash::Sha1);
        auto picture = [&hash](const QImage &img) {
            const int dims[] = { img.width(), img.height() };
            hash.addData(QByteArrayView(reinterpret_cast<const char *>(dims), sizeof(dims)));
            if (!img.isNull())
                hash.addData(QByteArrayView(reinterpret_cast<const char *>(img.constBits()), img.sizeInBytes()));
        };
        picture(p.tip.image);
        for (const QImage &img : p.tip.moreImages)
            picture(img);
        picture(p.texture.image);
        // The settings, without writing the pictures out as text again.
        BrushPreset bare = p;
        QImage dot(1, 1, QImage::Format_Grayscale8);
        dot.fill(0);
        bare.name.clear();
        bare.group.clear();
        if (!bare.tip.image.isNull())
            bare.tip.image = dot;
        bare.tip.moreImages.clear();
        if (!bare.texture.image.isNull())
            bare.texture.image = dot;
        hash.addData(QJsonDocument(bare.toJson()).toJson(QJsonDocument::Compact));
        hash.addData(QStringLiteral("1 %1 %2 %3 %4").arg(size.width()).arg(size.height()).arg(dpr)
                         .arg(color.rgba()).toLatin1());
        return QString::fromLatin1(hash.result().toHex());
    }

    // Keeps the folder from growing without end: the oldest files go.
    void trimCache(const QString &folder)
    {
        static bool done = false;
        if (done)
            return;
        done = true;
        const QFileInfoList files = QDir(folder).entryInfoList(QDir::Files, QDir::Time);
        for (qsizetype i = kMostCached; i < files.size(); ++i)
            QFile::remove(files[i].filePath());
    }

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

QString BrushListModel::previewCacheFolder()
{
    return QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + QStringLiteral("/brush-previews");
}

bool BrushListModel::isFavourite(const QString &id)
{
    return Preferences::instance()->value(QLatin1String(kFavouriteKey)).toStringList().contains(id);
}

void BrushListModel::setFavourite(const QString &id, bool on)
{
    QStringList ids = Preferences::instance()->value(QLatin1String(kFavouriteKey)).toStringList();
    ids.removeAll(id);
    if (on)
        ids.push_back(id);
    Preferences::instance()->setValue(QLatin1String(kFavouriteKey), ids);
}

BrushListModel::~BrushListModel()
{
    m_pool.clear();
    m_pool.waitForDone();
}

BrushListModel::BrushListModel(QObject *parent)
    : QAbstractListModel(parent)
{
    m_pool.setMaxThreadCount(1); // The pen keeps the other cores
    trimCache(previewCacheFolder());
    auto *lib = BrushLibrary::instance();
    connect(lib, &BrushLibrary::presetsChanged, this, [this] {
        beginResetModel();
        m_cache.clear();
        reload();
        endResetModel();
    });
    connect(lib, &BrushLibrary::presetChanged, this, [this](const QString &id) {
        auto old = m_cache.find(id);
        if (old != m_cache.end())
            old->size = {}; // Stale, but shown until the new one is there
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
    } else if (m_group == favouriteGroup()) {
        for (const BrushPreset *p : lib->allPresets())
            if (isFavourite(p->id))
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
    const QColor color = Theme::colors().text;
    const QString file = previewCacheFolder() + QLatin1Char('/') + previewKey(*p, m_size, m_dpr, color)
        + QStringLiteral(".png");
    QImage stored(file);
    if (!stored.isNull()) {
        stored.setDevicePixelRatio(m_dpr);
        m_cache.insert(id, { QPixmap::fromImage(stored), m_size, m_dpr, theme });
        return m_cache[id].pixmap;
    }
    draw(id);
    // Until then the old picture, if there is one of about this size.
    return it != m_cache.end() && it->theme == theme ? it->pixmap : QPixmap();
}

void BrushListModel::draw(const QString &id) const
{
    const BrushPreset *p = BrushLibrary::instance()->preset(id);
    if (!p || m_waiting.contains(id))
        return;
    m_waiting.insert(id);
    const BrushPreset preset = *p;
    const QSize size = m_size;
    const qreal dpr = m_dpr;
    const QString theme = Theme::current();
    const QColor color = Theme::colors().text;
    const QString folder = previewCacheFolder();
    auto *self = const_cast<BrushListModel *>(this);
    // The destructor waits for the thread, so `self` outlives the job; the
    // result is posted to it and dropped with it.
    m_pool.start([self, id, preset, size, dpr, theme, color, folder] {
        QImage img = renderBrushPreview(preset, size, color, dpr);
        QDir().mkpath(folder);
        QSaveFile out(folder + QLatin1Char('/') + previewKey(preset, size, dpr, color) + QStringLiteral(".png"));
        if (out.open(QIODevice::WriteOnly) && img.save(&out, "PNG"))
            out.commit();
        QMetaObject::invokeMethod(
            self,
            [self, id, img, size, dpr, theme]() mutable {
                self->m_waiting.remove(id);
                img.setDevicePixelRatio(dpr);
                ++self->m_renders;
                self->m_cache.insert(id, { QPixmap::fromImage(img), size, dpr, theme });
                const int row = self->rowOfId(id);
                if (row >= 0)
                    emit self->dataChanged(self->index(row), self->index(row), { PreviewRole });
            },
            Qt::QueuedConnection);
    });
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
