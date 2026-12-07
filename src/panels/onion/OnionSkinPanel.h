#pragma once

#include "core/Document.h"
#include "panels/PanelRegistry.h"

#include <QPointer>
#include <QWidget>

class QCheckBox;
class QComboBox;
class QToolButton;

namespace wp {

class SliderSpin;

// Onion skin and light table settings. Every widget has an objectName
// (onionEnabled, onionPrevious, ...) and edits apply live to the document.
class OnionSkinPanel : public QWidget {
    Q_OBJECT

public:
    OnionSkinPanel(const AppContext &ctx, QWidget *parent = nullptr);

    // Applies a change to the onion skin settings (the widgets call this).
    void applyOnion(const std::function<void(OnionSkinSettings &)> &fn);
    void applyView(const std::function<void(ViewOptions &)> &fn);

private:
    void refresh();

    QPointer<Document> m_doc;
    bool m_updating = false;
    QCheckBox *m_enabled = nullptr;
    SliderSpin *m_prev = nullptr;
    SliderSpin *m_next = nullptr;
    QComboBox *m_count = nullptr;
    SliderSpin *m_opacity = nullptr;
    QComboBox *m_mode = nullptr;
    QComboBox *m_filter = nullptr;
    QCheckBox *m_allLayers = nullptr;
    QWidget *m_prevColor = nullptr;
    QWidget *m_nextColor = nullptr;
    QCheckBox *m_lightTable = nullptr;
    SliderSpin *m_lightOpacity = nullptr;
};

} // namespace wp
