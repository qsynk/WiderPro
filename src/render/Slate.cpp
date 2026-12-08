#include "render/Slate.h"

#include <QFontMetrics>

namespace wp {

void paintSlate(QPainter &p, const Scene &scene, int frame, const QSize &size)
{
    const CutInfo &c = scene.cut;
    QStringList parts;
    if (!c.title.isEmpty())
        parts << c.title;
    if (!c.episode.isEmpty())
        parts << QStringLiteral("#%1").arg(c.episode);
    if (!c.part.isEmpty())
        parts << QStringLiteral("part %1").arg(c.part);
    if (!c.scene.isEmpty())
        parts << QStringLiteral("S.%1").arg(c.scene);
    if (!c.cut.isEmpty())
        parts << QStringLiteral("C.%1").arg(c.cut);
    parts << QStringLiteral("frame %1 / %2")
                 .arg(frame + 1, 4, 10, QLatin1Char('0'))
                 .arg(scene.frameCount);
    parts << QStringLiteral("%1 (%2)").arg(
        secondsPlusFrames(frame + 1, scene.fps), secondsPlusFrames(scene.frameCount, scene.fps));
    parts << QStringLiteral("%1 fps").arg(scene.fps);
    if (!c.artist.isEmpty())
        parts << c.artist;
    const QString line = parts.join(QStringLiteral("   "));

    p.save();
    p.resetTransform();
    QFont f = p.font();
    f.setPixelSize(std::max(10, size.height() / 40));
    f.setBold(true);
    p.setFont(f);
    const QFontMetrics fm(f);
    const int bar = fm.height() * 2;
    p.fillRect(QRect(0, size.height() - bar, size.width(), bar), QColor(0, 0, 0, 170));
    p.setPen(Qt::white);
    p.drawText(QRect(fm.height() / 2, size.height() - bar, size.width() - fm.height(), bar),
        Qt::AlignVCenter | Qt::AlignLeft, line);
    if (!c.memo.isEmpty()) {
        p.setPen(QColor(255, 220, 120));
        p.drawText(QRect(fm.height() / 2, size.height() - bar, size.width() - fm.height(), bar),
            Qt::AlignVCenter | Qt::AlignRight, c.memo);
    }
    p.restore();
}

} // namespace wp
