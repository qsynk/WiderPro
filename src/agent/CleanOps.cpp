#include "agent/CleanOps.h"

#include "agent/Ids.h"
#include "core/Document.h"
#include "core/Scene.h"
#include "tools/inkpaint/CleanCheck.h"

namespace wp::agent {

std::optional<Reply> cleanOperation(Document &doc, const QString &line, double grid)
{
    QStringList w = line.simplified().split(QLatin1Char(' '));
    if (w.takeFirst() != QLatin1String("cleanup"))
        return {};
    const Reply usage { QStringLiteral("cleanup [layer] [gap=px] [speck=px] [hole=px] | cleanup [layer] fix [N]"), true };
    cleancheck::Settings settings;
    Uid layer = 0;
    bool fix = false;
    int which = 0;
    for (const QString &word : std::as_const(w)) {
        bool ok = true;
        if (word == QLatin1String("layer")) {
            layer = doc.currentLayerUid();
        } else if (word == QLatin1String("fix") && !fix) {
            fix = true;
        } else if (fix && !which && word.toInt(&ok) > 0) {
            which = word.toInt();
        } else {
            const double v = word.section(QLatin1Char('='), 1).toDouble(&ok);
            const QString key = word.section(QLatin1Char('='), 0, 0);
            ok = ok && v >= 1 && v <= 500;
            if (key == QLatin1String("gap"))
                settings.gap = v;
            else if (key == QLatin1String("speck"))
                settings.speck = v;
            else if (key == QLatin1String("hole"))
                settings.hole = v;
            else
                ok = false;
        }
        if (!ok)
            return usage;
    }
    const Scene &scene = doc.scene();
    const auto found = cleancheck::check(scene, settings, layer);
    if (fix) {
        if (which > found.size())
            return Reply { QStringLiteral("no place %1").arg(which), true };
        const int done = cleancheck::repair(doc, which ? QVector<cleancheck::Finding> { found[which - 1] } : found);
        return Reply { QStringLiteral("ok %1 repaired, %2 left").arg(done).arg(cleancheck::check(scene, settings, layer).size()),
            false };
    }
    QStringList rows { QStringLiteral("%1 places").arg(found.size()) };
    for (int i = 0; i < found.size() && i < 100; ++i) {
        const cleancheck::Finding &f = found[i];
        const Layer *l = doc.layer(f.layer);
        const QRectF at = l->worldTransform(f.frame).mapRect(f.box).translated(scene.width / 2.0, scene.height / 2.0);
        const double sx = grid / scene.width, sy = grid / scene.height;
        rows << QStringLiteral("%1 %2 %3 F%4 at %5 %6 %7 %8%9")
                    .arg(i + 1)
                    .arg(f.kind == cleancheck::Kind::Gap ? "gap" : f.kind == cleancheck::Kind::Speck ? "speck" : "unpainted",
                        ids::layer(doc, f.layer))
                    .arg(f.frame + 1)
                    .arg(qRound(at.x() * sx))
                    .arg(qRound(at.y() * sy))
                    .arg(qRound(at.width() * sx))
                    .arg(qRound(at.height() * sy))
                    .arg(f.safe ? "" : " by-hand");
    }
    return Reply { rows.join(QLatin1Char('\n')), false };
}

} // namespace wp::agent
