#include "render/Effects.h"

namespace wp {

bool applyExtendedEffect(QImage &image, const LayerEffect &effect, double pixelsPerUnit, int frame)
{
    // Implemented by the compositing module.
    Q_UNUSED(image);
    Q_UNUSED(effect);
    Q_UNUSED(pixelsPerUnit);
    Q_UNUSED(frame);
    return false;
}

} // namespace wp
