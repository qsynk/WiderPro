#include "agent/Check.h"

#include "agent/Ids.h"
#include "agent/Objects.h"
#include "core/Document.h"
#include "io/spec/SpecCheck.h"
#include "lettering/Lettering.h"

#include <QLineF>

#include <algorithm>
#include <cmath>

namespace wp::agent {
namespace {
    constexpr int kMostLines = 12;

    QString number(double v) { return QString::number(std::lround(v)); }

    // "4 9 12 and 30 more"
    QString some(const Document &doc, const QVector<Uid> &uids)
    {
        QStringList out;
        for (qsizetype i = 0; i < uids.size() && i < 6; ++i)
            out << ids::of(doc, uids[i]);
        QString text = out.join(QLatin1Char(' '));
        if (uids.size() > 6)
            text += QStringLiteral(" and %1 more").arg(uids.size() - 6);
        return text;
    }

    bool seen(const Layer &layer, int frame)
    {
        for (const Layer *l = &layer; l && l->parent; l = l->parent)
            if (!l->visible || l->transform.channel(Channel::Opacity).valueAt(frame) <= 0.5)
                return false;
        return true;
    }

    double length(const VectorStroke &stroke)
    {
        double sum = 0;
        for (qsizetype i = 1; i < stroke.points.size(); ++i)
            sum += QLineF(stroke.points[i - 1].pos, stroke.points[i].pos).length();
        return sum;
    }
}

namespace {
    // Against the delivery rules of a studio, as Scene > Studio Spec Check does.
    Reply checkAgainstSpec(Document &doc, const QString &name)
    {
        QVector<io::SpecPreset> presets = io::builtinSpecPresets();
        presets += io::loadSpecPresets();
        QStringList names;
        for (const io::SpecPreset &preset : std::as_const(presets)) {
            if (!names.contains(preset.name))
                names << preset.name;
            // "Web" is enough for "Web 1280x720".
            if (name.isEmpty() || !preset.name.startsWith(name, Qt::CaseInsensitive))
                continue;
            const auto found = io::checkSpec(doc.scene(), preset);
            QStringList out { QStringLiteral("%1: %2 findings").arg(preset.name).arg(found.size()) };
            for (qsizetype i = 0; i < found.size() && i < kMostLines; ++i)
                out << found[i].message.left(160);
            return { out.join(QLatin1Char('\n')) };
        }
        return { QStringLiteral("check spec NAME: %1").arg(names.join(QLatin1String(" | "))), true };
    }
}

Reply checkPicture(Document &doc, const QString &words)
{
    const Scene &scene = doc.scene();
    if (words == QLatin1String("spec") || words.startsWith(QLatin1String("spec ")))
        return checkAgainstSpec(doc, words.mid(5).trimmed());
    int frame = doc.currentFrame();
    if (!words.isEmpty()) {
        bool ok = false;
        frame = words.toInt(&ok) - 1;
        if (!ok || frame < 0 || frame >= scene.frameCount)
            return { QStringLiteral("check [FRAME], 1..%1").arg(scene.frameCount), true };
    }
    QStringList out;
    const auto add = [&out](const QString &line) { out << line; };
    for (const Layer *layer : scene.layersInOrder()) {
        if (!layer->isDrawingLayer() || layer->draft || layer->drawings.empty())
            continue;
        const QString id = ids::layer(doc, layer->uid);
        const QString name = layer->exposure.value(frame);
        const auto found = layer->drawings.find(name);
        if (name.isEmpty() || found == layer->drawings.end() || found->second.isEmpty()) {
            const bool elsewhere = std::any_of(layer->drawings.begin(), layer->drawings.end(),
                [](const auto &d) { return !d.second.isEmpty(); });
            if (elsewhere)
                add(QStringLiteral("%1 shows nothing on F%2, but has drawings").arg(id).arg(frame + 1));
            else
                add(QStringLiteral("%1 \"%2\" is empty").arg(id, layer->name.left(30)));
            continue;
        }
        const Drawing &drawing = found->second;
        if (!seen(*layer, frame)) {
            add(QStringLiteral("%1 has art but is not seen (hidden or op=0)").arg(id));
            continue;
        }
        const QTransform toLocal = gridToLocal(scene, *layer, frame, 1000);
        const QTransform toGrid = toLocal.inverted();
        const QRectF page = toLocal.mapRect(QRectF(0, 0, 1000, 1000));
        QVector<Uid> outside;
        for (const ArtContent &art : drawing.art) {
            for (const VectorStroke &s : art.strokes) {
                const QRectF box = s.bounds();
                if (!box.intersects(page)) {
                    outside << s.uid;
                    continue;
                }
                // An outline that all but closes lets a fill run out.
                if (s.closed || s.points.size() < 4 || out.size() >= kMostLines)
                    continue;
                const double gap = QLineF(s.points.first().pos, s.points.last().pos).length();
                if (gap <= std::max(1.0, double(s.width) / 2) || gap > 40 || gap > 0.12 * length(s))
                    continue;
                const QPointF at = toGrid.map(s.points.last().pos);
                add(QStringLiteral("%1 stroke %2 nearly closes: gap %3 px at %4 %5")
                        .arg(id, ids::of(doc, s.uid), number(gap), number(at.x()), number(at.y())));
            }
            QSet<QString> balloons;
            for (const FillRegion &f : art.fills) {
                if (!f.path.boundingRect().intersects(page))
                    outside << f.uid;
                if (const QString balloon = lettering::balloonId(f);
                    !balloon.isEmpty() && !balloons.contains(balloon) && out.size() < kMostLines) {
                    balloons.insert(balloon);
                    QTransform placement;
                    if (const auto b = lettering::balloonOf(art, balloon, &placement)) {
                        ArtContent copy = art;
                        if (lettering::put(copy, *b, placement).overflow)
                            add(QStringLiteral("%1 balloon %2: the words do not fit")
                                    .arg(id, ids::of(doc, lettering::lettersOf(art, balloon))));
                    }
                }
            }
        }
        if (!outside.isEmpty())
            add(QStringLiteral("%1: %2 outside the page (ids %3)").arg(id).arg(outside.size()).arg(some(doc, outside)));
    }
    if (out.isEmpty())
        return { QStringLiteral("ok F%1 nothing found").arg(frame + 1) };
    if (out.size() > kMostLines)
        out = out.mid(0, kMostLines) << QStringLiteral("and %1 more").arg(out.size() - kMostLines);
    out.prepend(QStringLiteral("F%1:").arg(frame + 1));
    return { out.join(QLatin1Char('\n')) };
}

} // namespace wp::agent
