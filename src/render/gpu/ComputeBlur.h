#pragma once
#include <QImage>

namespace wp::gpu {
struct BlurTimings {
    qint64 uploadNs = 0, computeNs = 0, readbackNs = 0;
};
// False leaves image untouched. Explicit measurement also permits software
// contexts and fences each stage. Production never enables those fences.
bool computeBlur(QImage &image, int rx, int ry, int passes, BlurTimings *measure = nullptr);
}
