#pragma once

#include "core/Drawing.h"
#include "core/Types.h"
#include "panels/PanelRegistry.h"

#include <QHash>
#include <QPixmap>
#include <QWidget>

class QListWidget;
class QListWidgetItem;
class QSlider;

namespace wp {

class Document;

// Substitutes drawing `name` of the current layer over the selected cells, or over the
// current hold. Returns false when nothing could be done.
bool substituteDrawing(Document *doc, const QString &name);
// Replaces the drawing of the current hold with the previous/next drawing of the layer (wraps).
bool stepSubstitution(Document *doc, int direction);

// Thumbnails of every drawing of the current layer; click one to substitute it.
class DrawingSubstitutionsPanel : public QWidget {
    Q_OBJECT

public:
    DrawingSubstitutionsPanel(const AppContext &ctx, QWidget *parent = nullptr);

    int thumbnailSize() const { return m_size; }
    void setThumbnailSize(int size);
    int itemCount();
    // Applies pending (coalesced) updates immediately.
    void flush();
    // Number of thumbnails rendered so far (cache misses), for tests.
    int renderCount() const { return m_renderCount; }
    int cachedCount() const { return int(m_cache.size()); }
    // Same as clicking the thumbnail of `name`.
    void substitute(const QString &name) { substituteDrawing(m_doc, name); }

private:
    void rebuild();
    void updateHighlight();
    QPixmap thumbnail(const QString &name);
    QString exposedName() const;
    void newDrawing();
    void duplicateDrawing();
    void renameDrawing();
    void deleteDrawing();
    void toggleMark(DrawingMark mark);

    Document *m_doc;
    QListWidget *m_list;
    QSlider *m_slider;
    QHash<QString, QPixmap> m_cache; // by drawing name, for m_cacheLayer
    Uid m_cacheLayer = 0;
    int m_size = 72;
    int m_renderCount = 0;
    bool m_dirty = false;
};

} // namespace wp
