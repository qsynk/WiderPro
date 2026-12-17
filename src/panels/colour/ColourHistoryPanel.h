#pragma once

// Dockable Colour History panel (G42): remembers recently picked/edited colours,
// persists across sessions, and lets the user re-select or add them to the palette.

#include "core/Types.h"
#include "panels/PanelRegistry.h"

#include <QColor>
#include <QTimer>
#include <QVector>
#include <QWidget>

class QLabel;
class QPushButton;

namespace wp {

class ColourHistoryGrid;

class ColourHistoryPanel : public QWidget {
    Q_OBJECT

public:
    static constexpr int kDefaultMaxEntries = 64;

    ColourHistoryPanel(const AppContext &ctx, QWidget *parent = nullptr);

    const QVector<QColor> &colors() const { return m_colors; }
    int maxEntries() const { return m_maxEntries; }
    void setMaxEntries(int maxEntries);

    // Records `color` at the front (deduplicating by RGBA).
    void recordColor(const QColor &color);
    void removeAt(int index);
    void clearHistory();

    // Selects a matching swatch in the active palette or creates one and selects it.
    ColorId pickColor(const QColor &color, bool forceNewSwatch = false);

    // Persistence via Preferences ("colour/history").
    void setPersistenceEnabled(bool on) { m_persist = on; }
    bool persistenceEnabled() const { return m_persist; }
    void loadFromPreferences();
    void saveToPreferences() const;

signals:
    void historyChanged();

private:
    void recordCurrentDocumentColor();
    void updateHeader();

    AppContext m_ctx;
    QVector<QColor> m_colors;
    int m_maxEntries = kDefaultMaxEntries;
    bool m_persist = true;
    bool m_internalPick = false;

    QTimer m_settleTimer;
    QLabel *m_countLabel = nullptr;
    QPushButton *m_clearBtn = nullptr;
    ColourHistoryGrid *m_grid = nullptr;
};

} // namespace wp
