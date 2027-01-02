#include "agent/SelectionAgent.h"

#include "core/Document.h"
#include "tools/SelectionOps.h"
#include "tools/SelectionSteps.h"
#include "tools/ToolManager.h"
#include "tools/select/EditTools.h"
#include "tools/select/MagneticLassoTool.h"
#include "tools/select/SelectionPaint.h"

#include <cmath>

namespace wp::agent {

namespace {

    Reply bad(const QString &why)
    {
        return { why, true };
    }

    const QString kUsage = QStringLiteral(
        "sel rect X Y W H | poly X Y ... | lasso X Y ... [add|sub|and], sel fill|clear|copy|invert|none, "
        "sel grow|shrink PX");

    Reply done(const Document &doc, double grid, int frame)
    {
        if (!doc.hasSelection())
            return { QStringLiteral("ok none") };
        const Scene &scene = doc.scene();
        const QRectF r = scene.cameraToOutput(frame).mapRect(doc.selection().bounds());
        const double sx = grid / scene.width, sy = grid / scene.height;
        return { QStringLiteral("ok box %1 %2 %3 %4")
                     .arg(std::lround(r.x() * sx))
                     .arg(std::lround(r.y() * sy))
                     .arg(std::lround(r.width() * sx))
                     .arg(std::lround(r.height() * sy)) };
    }

} // namespace

bool isSelectionOperation(const QString &verb)
{
    return verb == QLatin1String("sel");
}

Reply selectionOperation(const AppContext &ctx, const QString &line, int frame, double grid)
{
    Document &doc = *ctx.doc;
    QStringList words = line.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    if (words.size() < 2)
        return bad(kUsage);
    words.removeFirst();
    const QString what = words.takeFirst();
    const Scene &scene = doc.scene();

    if (what == QLatin1String("rect") || what == QLatin1String("poly")
        || what == QLatin1String("lasso")) {
        SelectionMask::Op op = SelectionMask::Op::Replace;
        if (!words.isEmpty()) {
            const QString last = words.last();
            if (last == QLatin1String("add"))
                op = SelectionMask::Op::Add, words.removeLast();
            else if (last == QLatin1String("sub"))
                op = SelectionMask::Op::Subtract, words.removeLast();
            else if (last == QLatin1String("and"))
                op = SelectionMask::Op::Intersect, words.removeLast();
        }
        QVector<double> n;
        for (const QString &w : std::as_const(words)) {
            bool ok = false;
            const double v = w.toDouble(&ok);
            if (!ok || !std::isfinite(v) || std::abs(v) > 1e6 || n.size() >= 2000)
                return bad(kUsage);
            n << v;
        }
        const QTransform toStage = scene.cameraToOutput(frame).inverted();
        const auto at = [&](double x, double y) {
            return toStage.map(QPointF(x * scene.width / grid, y * scene.height / grid));
        };
        QPainterPath path;
        if (what == QLatin1String("rect")) {
            if (n.size() != 4 || n[2] <= 0 || n[3] <= 0)
                return bad(kUsage);
            path.addPolygon(QPolygonF { at(n[0], n[1]), at(n[0] + n[2], n[1]),
                at(n[0] + n[2], n[1] + n[3]), at(n[0], n[1] + n[3]) });
        } else if (n.size() < 6 || n.size() % 2) {
            return bad(kUsage);
        } else if (what == QLatin1String("poly")) {
            QPolygonF polygon;
            for (int i = 0; i < n.size(); i += 2)
                polygon << at(n[i], n[i + 1]);
            path.addPolygon(polygon);
        } else {
            // The tool itself, led along the points and closed at the start.
            MagneticLassoTool lasso;
            lasso.setContext(&doc, nullptr, nullptr);
            if (auto *used = ctx.tools
                    ? qobject_cast<MagneticLassoTool *>(ctx.tools->tool(QStringLiteral("magneticlasso")))
                    : nullptr)
                lasso.settings() = used->settings();
            ToolEvent e;
            e.modifiers = op == SelectionMask::Op::Add ? Qt::KeyboardModifiers(Qt::ShiftModifier)
                : op == SelectionMask::Op::Subtract ? Qt::KeyboardModifiers(Qt::AltModifier)
                : op == SelectionMask::Op::Intersect
                ? Qt::KeyboardModifiers(Qt::ShiftModifier | Qt::AltModifier)
                : Qt::KeyboardModifiers();
            e.stagePos = e.viewPos = at(n[0], n[1]);
            lasso.press(e);
            for (int i = 2; i < n.size(); i += 2) {
                // In short steps, as a pen would go.
                const QPointF from = e.stagePos, to = at(n[i], n[i + 1]);
                const int steps = std::clamp(int(QLineF(from, to).length() / 40) + 1, 1, 200);
                for (int s = 1; s <= steps; ++s) {
                    e.stagePos = e.viewPos = from + (to - from) * (double(s) / steps);
                    lasso.move(e);
                }
            }
            lasso.release(e);
            if (!doc.hasSelection())
                return bad(QStringLiteral("nothing selected: the points enclose no area"));
            return done(doc, grid, frame);
        }
        path.closeSubpath();
        doc.setSelection(doc.selection().combine(SelectionMask::fromPath(path), op),
            QStringLiteral("Selection"));
        return done(doc, grid, frame);
    }

    if (what == QLatin1String("none")) {
        doc.clearSelection();
        return done(doc, grid, frame);
    }
    if (!doc.hasSelection())
        return bad(QStringLiteral("nothing is selected"));
    QString why;
    bool ok = false;
    if (what == QLatin1String("invert") && words.isEmpty()) {
        ok = selops::invertSelection(doc);
    } else if ((what == QLatin1String("grow") || what == QLatin1String("shrink"))
        && words.size() == 1) {
        const int px = words.first().toInt(&ok);
        if (!ok || px < 1 || px > 500)
            return bad(QStringLiteral("sel grow|shrink 1..500"));
        ok = what == QLatin1String("grow") ? selops::growSelection(doc, px)
                                          : selops::shrinkSelection(doc, px);
    } else if (what == QLatin1String("outline") && words.size() >= 1 && words.size() <= 2) {
        static const QStringList sides { "inside", "centre", "outside" };
        const int width = words.first().toInt(&ok);
        const int side = words.size() > 1 ? sides.indexOf(words[1]) : 1;
        if (!ok || width < 1 || width > 500 || side < 0)
            return bad(QStringLiteral("sel outline 1..500 [inside|centre|outside]: in the current colour, on a new layer"));
        ok = selops::addOutline(doc, width, selops::Alignment(side));
        why = QStringLiteral("choose a visible colour and a selection with a clear edge");
    } else if (what == QLatin1String("feather") && words.size() == 1) {
        const double radius = words.first().toDouble(&ok);
        if (!ok || !(radius > 0 && radius <= 500))
            return bad(QStringLiteral("sel feather 0..500"));
        doc.setSelection(doc.selection().feathered(radius), QStringLiteral("Selection"));
        ok = true;
    } else if (what == QLatin1String("fill") && words.isEmpty()) {
        ok = selsteps::fill(doc, &why);
    } else if (what == QLatin1String("clear") && words.isEmpty()) {
        auto *cutter = ctx.tools
            ? qobject_cast<CutterTool *>(ctx.tools->tool(QStringLiteral("cutter")))
            : nullptr;
        ok = selsteps::clear(doc, cutter, &why);
    } else if (what == QLatin1String("copy") && words.isEmpty()) {
        ok = selsteps::copyToLayer(doc, &why);
    } else {
        return bad(kUsage);
    }
    if (!ok)
        return bad(why.isEmpty() ? QStringLiteral("nothing changed") : why);
    return done(doc, grid, frame);
}

} // namespace wp::agent
