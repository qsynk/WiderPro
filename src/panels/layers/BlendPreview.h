#pragma once

#include "canvas/CanvasView.h"

#include <QAbstractItemView>
#include <QComboBox>
#include <QEvent>
#include <QPointer>

namespace wp {

// Both layer panels use the same popup lifetime. Highlighting changes only
// the canvas snapshot. The panel's activated handler owns the undo command.
class BlendPreview final : public QObject {
public:
    BlendPreview(QComboBox *combo, CanvasView *canvas)
        : QObject(combo)
        , m_canvas(canvas)
    {
        combo->setObjectName(QStringLiteral("layerBlendMode"));
        if (!canvas)
            return;
        combo->view()->installEventFilter(this);
        connect(combo, &QComboBox::highlighted, this, [this, combo](int index) {
            if (m_canvas && combo->view()->isVisible()) {
                m_canvas->previewBlend(index);
                m_active = true;
            }
        });
        connect(combo, &QComboBox::activated, this, [this]() { reset(); });
    }

    ~BlendPreview() override { reset(); }

protected:
    bool eventFilter(QObject *, QEvent *event) override
    {
        if (event->type() == QEvent::Hide)
            reset();
        return false;
    }

private:
    void reset()
    {
        if (m_active && m_canvas)
            m_canvas->clearBlendPreview();
        m_active = false;
    }
    QPointer<CanvasView> m_canvas;
    bool m_active = false;
};

} // namespace wp
