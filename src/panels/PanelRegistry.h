#pragma once

#include <QString>
#include <QVector>
#include <Qt>

#include <functional>

class QMainWindow;
class QWidget;

namespace wp {

class CanvasView;
class Document;
class PlaybackController;
class ToolManager;

// Everything a panel may need. Passed to panel factories.
struct AppContext {
    Document *doc = nullptr;
    ToolManager *tools = nullptr;
    CanvasView *canvas = nullptr;
    PlaybackController *playback = nullptr;
    QMainWindow *window = nullptr;
};

// A dockable panel ("view"). Register in the panel's .cpp:
//
//   WP_REGISTER_PANEL({
//       "timeline", QT_TRANSLATE_NOOP("wp::Panels", "Timeline"), Qt::BottomDockWidgetArea,
//       true, 10, "bottom",
//       [](const wp::AppContext &ctx, QWidget *parent) -> QWidget * { return new TimelinePanel(ctx,
//       parent); }
//   })
struct PanelInfo {
    QString id; // "timeline"
    const char *title; // Untranslated title (QT_TRANSLATE_NOOP("wp::Panels", ...))
    Qt::DockWidgetArea area = Qt::RightDockWidgetArea;
    bool visibleByDefault = true;
    int order = 100; // Lower first within its area
    QString tabGroup; // Panels with the same group are tabbed together
    std::function<QWidget *(const AppContext &, QWidget *)> create;
    // A title that depends on what is open, instead of `title`.
    std::function<QString(const AppContext &)> titleNow {};
};

class PanelRegistry {
public:
    static bool add(const PanelInfo &info);
    static QVector<PanelInfo> panels(); // Sorted by area, then order
};

} // namespace wp

#define WP_PANEL_CONCAT_INNER(a, b) a##b
#define WP_PANEL_CONCAT(a, b) WP_PANEL_CONCAT_INNER(a, b)
#define WP_REGISTER_PANEL(...)                                                                     \
    namespace {                                                                                    \
        [[maybe_unused]] const bool WP_PANEL_CONCAT(wpPanelRegistered_, __LINE__)                  \
            = ::wp::PanelRegistry::add(::wp::PanelInfo __VA_ARGS__);                               \
    }
