#include "agent/GuideAgent.h"

#include "agent/Ids.h"
#include "core/Document.h"

#include <cmath>

namespace wp::agent {

bool isGuideOperation(const QString &verb)
{
    return verb == QLatin1String("ruler");
}

Reply guideOperation(const AppContext &ctx, const QString &line, int frame, double grid)
{
    const QString usage = QStringLiteral(
        "ruler X Y DEG [step=DEG] [marks=PX|golden=PX] [layer=ID], ruler list, ruler rm N|all");
    Document &doc = *ctx.doc;
    QStringList words = line.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    if (words.size() < 2)
        return { usage, true };
    words.removeFirst();
    const Scene &scene = doc.scene();
    if (words.first() == QLatin1String("list")) {
        QStringList rows;
        for (int i = 0; i < scene.guides.size(); ++i) {
            const Guide &g = scene.guides[i];
            QString row = QStringLiteral("%1 %2").arg(i + 1).arg(Guide::typeName(g.type));
            if (g.type == Guide::Type::Ruler)
                row += QStringLiteral(" %1deg").arg(std::lround(g.angle));
            if (g.layer)
                row += QStringLiteral(" layer=") + ids::layer(doc, g.layer);
            if (!g.enabled)
                row += QStringLiteral(" off");
            rows << row;
        }
        return { rows.isEmpty() ? QStringLiteral("ok none") : rows.join(QStringLiteral("; ")) };
    }
    if (words.first() == QLatin1String("rm") && words.size() == 2) {
        bool ok = false;
        const int n = words[1].toInt(&ok);
        const bool all = words[1] == QLatin1String("all");
        if (!all && (!ok || n < 1 || n > scene.guides.size()))
            return { usage, true };
        doc.modifyGuides(QStringLiteral("Remove Guide"), [all, n](QVector<Guide> &gs) {
            if (all)
                gs.clear();
            else
                gs.removeAt(n - 1);
        });
        return { QStringLiteral("ok") };
    }
    if (words.size() < 3)
        return { usage, true };
    bool okX = false, okY = false, okA = false;
    const double x = words[0].toDouble(&okX), y = words[1].toDouble(&okY),
                 angle = words[2].toDouble(&okA);
    if (!okX || !okY || !okA || std::abs(x) > 1e6 || std::abs(y) > 1e6 || std::abs(angle) > 360)
        return { usage, true };
    Guide guide = Guide::create(Guide::Type::Ruler);
    guide.origin = scene.cameraToOutput(frame).inverted().map(
        QPointF(x * scene.width / grid, y * scene.height / grid));
    guide.angle = angle;
    for (const QString &word : words.mid(3)) {
        const QString key = word.section(QLatin1Char('='), 0, 0);
        const QString value = word.section(QLatin1Char('='), 1);
        bool ok = false;
        const double v = value.toDouble(&ok);
        if (key == QLatin1String("step") && ok && v >= 1 && v <= 90) {
            guide.angleStep = v;
        } else if ((key == QLatin1String("marks") || key == QLatin1String("golden")) && ok && v >= 4
            && v <= 10000) {
            guide.marks = key == QLatin1String("golden") ? Guide::Marks::Golden : Guide::Marks::Equal;
            guide.spacing = v;
        } else if (key == QLatin1String("layer")) {
            guide.layer = ids::find(doc, value);
            if (!guide.layer || !doc.layer(guide.layer))
                return { QStringLiteral("no layer %1").arg(value.left(20)), true };
        } else {
            return { usage, true };
        }
    }
    doc.modifyGuides(QStringLiteral("Add Guide"), [guide](QVector<Guide> &gs) { gs << guide; });
    return { QStringLiteral("ok %1").arg(doc.scene().guides.size()) };
}

} // namespace wp::agent
