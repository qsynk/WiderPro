#pragma once

#include "core/Layer.h"
#include "widgets/kit/Kit.h"

#include <QPointer>

class QMenu;

namespace wp {

class CanvasView;

// The blend mode of the current layer: the modes in groups, and the canvas
// shows the one under the pointer before it is chosen. The items are
// blendModeNames(), so an index is a BlendMode.
class BlendChoice : public kit::Choice {
    Q_OBJECT

public:
    explicit BlendChoice(CanvasView *canvas, QWidget *parent = nullptr);
    ~BlendChoice() override;

    // Folders may also pass their contents through.
    void setContainer(bool container);
    void showPopup() override;
    void hidePopup() override;
    QMenu *menu() const;

    // Modes that stand at the top of the list (preference
    // "layers/favouriteBlends").
    static QVector<BlendMode> favourites();
    static void setFavourite(BlendMode mode, bool on);

private:
    void preview(int index);
    void endPreview();

    QPointer<CanvasView> m_canvas;
    QPointer<QMenu> m_menu;
    bool m_open = false;
};

} // namespace wp
