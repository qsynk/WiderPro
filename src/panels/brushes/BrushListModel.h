#pragma once

#include <QAbstractListModel>
#include <QHash>
#include <QPixmap>
#include <QSize>
#include <QString>

namespace wp {

// The presets of one brush group, or a mix of groups, with lazily rendered stroke previews. A
// preview is cached per preset id and re-rendered when the preset's settings,
// the preview size, the device pixel ratio or the theme change.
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

    // The tool that uses presets of `group` ("eraser" for the eraser group).
    static QString toolIdForGroup(const QString &group);

    // Two groups are not real ones: all presets, and those used last.
    static QString allGroup() { return QStringLiteral("*all"); }
    static QString recentGroup() { return QStringLiteral("*recent"); }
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
    QPixmap preview(int row) const;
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

    QString m_group, m_filter;
    QVector<QString> m_ids;
    QSize m_size { 240, 40 };
    qreal m_dpr = 1.0;
    mutable QHash<QString, Entry> m_cache;
    mutable int m_renders = 0;
};

} // namespace wp
