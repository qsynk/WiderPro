#include "render/AlphaLock.h"

#include <algorithm>

namespace wp {

void restoreAlpha(QImage &target, const QRect &rect, const QImage &reference, const QPoint &refOffset)
{
    if (target.isNull())
        return;
    const QRect area = rect.intersected(target.rect());
    if (area.isEmpty())
        return;
    const QRect refArea = reference.rect().translated(-refOffset); // In target pixels
    for (int y = area.top(); y <= area.bottom(); ++y) {
        auto *row = reinterpret_cast<QRgb *>(target.scanLine(y));
        const bool refRowOk = y >= refArea.top() && y <= refArea.bottom();
        const QRgb *refRow = refRowOk
            ? reinterpret_cast<const QRgb *>(reference.constScanLine(y + refOffset.y()))
            : nullptr;
        for (int x = area.left(); x <= area.right(); ++x) {
            QRgb &px = row[x];
            if (!refRow || x < refArea.left() || x > refArea.right()) {
                px = 0;
                continue;
            }
            const QRgb ref = refRow[x + refOffset.x()];
            const int want = qAlpha(ref);
            const int have = qAlpha(px);
            if (want == have)
                continue;
            if (want == 0) {
                px = 0;
            } else if (have == 0) {
                px = ref;
            } else {
                // Premultiplied: scale every channel so alpha becomes `want`.
                auto scale = [&](int c) { return std::min(want, (c * want + have / 2) / have); };
                px = qRgba(scale(qRed(px)), scale(qGreen(px)), scale(qBlue(px)), want);
            }
        }
    }
}

void restoreAlpha(QImage &target, const QImage &reference)
{
    restoreAlpha(target, target.rect(), reference, QPoint(0, 0));
}

} // namespace wp
