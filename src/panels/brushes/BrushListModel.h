#pragma once

#include <QAbstractListModel>
#include <QHash>
#include <QPixmap>
#include <QSize>
#include <QString>
#include <QSet>
#include <QThreadPool>

namespace wp {

// The presets of one brush group, or a mix of groups, with stroke previews.
// They are drawn on a thread of their own when first asked for and kept on
// disk; one is drawn again when the preset's settings, the preview size, the
// device pixel ratio or the theme change.
class BrushListModel : public QAbstractListModel {
    Q_OBJECT

public:
    enum Roles {
        IdRole = Qt::UserRole + 1,
        ModifiedRole, // A built-in changed by the user
        BuiltinRole,
        CurrentRole, // The preset the group's tool uses
        PreviewRole, // QPixmap (rendered on demand)
    };

    explicit BrushListModel(QObject *parent = nullptr);
    ~BrushListModel() override;

    // The tool that uses presets of `group` ("eraser" for the eraser group).
    static QString toolIdForGroup(const QString &group);

    // Two groups are not real ones: all presets, and those used last.
    static QString allGroup() { return QStringLiteral("*all"); }
    static QString recentGroup() { return QStringLiteral("*recent"); }
    static QString favouriteGroup() { return QStringLiteral("*favourites"); }
    static bool isFavourite(const QString &id);
    static void setFavourite(const QString &id, bool on);
    void setGroup(const QString &group);
    // Only presets with `text` in their name, from every group; empty: the group.
    void setFilter(const QString &text);
    QString filter() const { return m_filter; }
    static void rememberUse(const QString &id);
    QString group() const { return m_group; }
    void setPreviewSize(const QSize &logicalSize, qreal dpr);
    QSize previewSize() const { return m_size; }

    QString idAt(int row) const;
    int rowOfId(const QString &id) const;
    int currentRow() const; // Row of the group's current preset, or -1
    // Empty until it is drawn; dataChanged tells when it is.
    QPixmap preview(int row) const;
    // Where previews are kept between runs.
    static QString previewCacheFolder();
    int previewRenderCount() const { return m_renders; }
    int renderedCount() const { return m_renders; }
    bool hasCachedPreview(const QString &id) const { return m_cache.contains(id); }

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    Qt::ItemFlags flags(const QModelIndex &index) const override;
    Qt::DropActions supportedDropActions() const override { return Qt::CopyAction; }
    Qt::DropActions supportedDragActions() const override { return Qt::CopyAction; }
    QStringList mimeTypes() const override;
    QMimeData *mimeData(const QModelIndexList &indexes) const override;
    // Moves the dragged preset before `row` (-1: onto `parent`, i.e. before that row).
    bool dropMimeData(const QMimeData *data, Qt::DropAction action, int row, int column,
        const QModelIndex &parent) override;

private:
    struct Entry {
        QPixmap pixmap;
        QSize size;
        qreal dpr = 1;
        QString theme;
    };
    void reload();
    void draw(const QString &id) const; // On the preview thread

    QString m_group, m_filter;
    QVector<QString> m_ids;
    QSize m_size { 240, 40 };
    qreal m_dpr = 1.0;
    mutable QHash<QString, Entry> m_cache;
    mutable int m_renders = 0;
    mutable QSet<QString> m_waiting;
    mutable QThreadPool m_pool;
};

} // namespace wp
