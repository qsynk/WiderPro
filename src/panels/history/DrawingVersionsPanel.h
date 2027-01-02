#pragma once

// Earlier versions of the drawing on the current layer and frame (G191): small
// pictures, a larger look at the chosen one, and putting it back as one step.

#include "core/DrawingHistory.h"
#include "panels/PanelRegistry.h"

#include <QImage>
#include <QTimer>
#include <QWidget>

class QListWidget;

namespace wp {

namespace kit {
    class IconButton;
    class SliderBar;
}

class DrawingVersionsPanel : public QWidget {
    Q_OBJECT

public:
    DrawingVersionsPanel(const AppContext &ctx, QWidget *parent = nullptr);

    QListWidget *list() const { return m_list; }
    void refresh();
    void putBack();
    void keepNow();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
    void showEvent(QShowEvent *event) override;

private:
    void later(); // Refreshes once the events are through
    void drawOne(); // Makes one missing small picture
    QImage picture(quint64 id, const QSize &size) const;
    quint64 chosen() const;
    void update_();

    AppContext m_ctx;
    QListWidget *m_list = nullptr;
    QWidget *m_look = nullptr;
    kit::IconButton *m_keep = nullptr, *m_back = nullptr, *m_remove = nullptr;
    kit::SliderBar *m_limit = nullptr;
    QImage m_shown; // The chosen version
    bool m_now = false; // The pointer is held: the drawing as it is
    QTimer m_refresh, m_draw;
};

} // namespace wp
