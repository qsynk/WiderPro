#include "tools/inbetween/InbetweenOps.h"

#include "core/Document.h"

#include <QCoreApplication>
#include <QSet>

#include <algorithm>

namespace wp::inbetween {

namespace {

    QString tr(const char *s)
    {
        return QCoreApplication::translate("wp::Inbetween", s);
    }

    bool isBetween(const Layer &layer, const QString &name)
    {
        const Drawing *d = layer.findDrawing(name);
        return d && d->mark == DrawingMark::InBetween;
    }

} // namespace

Keys keysAt(const Layer &layer, int frame)
{
    Keys out;
    const QVector<QString> &cells = layer.exposure;
    if (frame < 0 || frame >= cells.size())
        return out;
    int at = frame;
    while (at >= 0 && (cells[at].isEmpty() || isBetween(layer, cells[at])))
        --at;
    if (at < 0)
        return out;
    const QString from = cells[at];
    while (at > 0 && cells[at - 1] == from)
        --at;
    int next = at + 1;
    while (next < cells.size() && (cells[next].isEmpty() || cells[next] == from || isBetween(layer, cells[next])))
        ++next;
    if (next >= cells.size())
        return out;
    out.from = from;
    out.to = cells[next];
    out.start = at;
    out.end = next;
    return out;
}

int roomFor(const Keys &keys, int step)
{
    return keys.valid() && step > 0 ? std::max(0, (keys.end - keys.start - 1) / step) : 0;
}

int make(Document &doc, Uid uid, int frame, const Options &options, QString *error)
{
    const auto fail = [error](const QString &why) {
        if (error)
            *error = why;
        return 0;
    };
    Layer *layer = doc.scene().findLayer(uid);
    if (!layer || !layer->isDrawingLayer() || layer->isEffectivelyLocked())
        return fail(tr("Choose a drawing layer that is not locked."));
    const Keys keys = keysAt(*layer, frame);
    if (!keys.valid())
        return fail(tr("There are no two key drawings here: one at this frame and a later one."));
    const int count = roomFor(keys, options.step);
    if (count < 1)
        return fail(tr("There is no room. Hold the first drawing longer, then make the in-betweens."));
    const Drawing a = *layer->findDrawing(keys.from), b = *layer->findDrawing(keys.to);
    if (geom::shapesOf(a).isEmpty() || geom::shapesOf(b).isEmpty())
        return fail(tr("Both key drawings need vector lines or fills: painted pixels are not in-betweened."));
    const QVector<geom::ShapePair> pairs = geom::pairShapes(a, b, options.pairs);

    QVector<double> ticks;
    for (const InbetweenChart &chart : std::as_const(layer->charts))
        if (chart.fromDrawing == keys.from && chart.toDrawing == keys.to && chart.ticks.size() == count)
            ticks = chart.ticks;
    std::sort(ticks.begin(), ticks.end());

    // The drawings that were made here before and are shown nowhere else.
    QSet<QString> old;
    for (int f = keys.start; f < keys.end; ++f)
        if (isBetween(*layer, layer->exposure[f]))
            old.insert(layer->exposure[f]);
    for (int f = 0; f < layer->exposure.size(); ++f)
        if (f < keys.start || f >= keys.end)
            old.remove(layer->exposure[f]);

    const QString text = tr("Make In-betweens");
    doc.beginMacro(text);
    for (const QString &name : std::as_const(old))
        doc.deleteDrawing(uid, name);
    // The first drawing keeps the first step, then one drawing each step; the
    // last is held up to the second key.
    layer = doc.scene().findLayer(uid);
    QVector<QString> cells = layer->exposure;
    for (int f = keys.start; f < keys.end; ++f)
        cells[f] = keys.from;
    for (int k = 1; k <= count; ++k) {
        const double t = ticks.isEmpty() ? geom::eased(options.ease, double(k) / (count + 1))
                                         : std::clamp(ticks[k - 1], 0.0, 1.0);
        Drawing d = geom::between(a, b, pairs, t);
        QString name = QStringLiteral("%1.%2").arg(keys.from).arg(k);
        while (doc.scene().findLayer(uid)->findDrawing(name))
            name += QLatin1Char('\'');
        d.name = name;
        doc.setDrawing(uid, d, text);
        const int first = keys.start + k * options.step;
        for (int f = first; f < keys.end; ++f)
            cells[f] = name;
    }
    doc.setExposure(uid, cells, text);
    doc.endMacro();
    return count;
}

} // namespace wp::inbetween
