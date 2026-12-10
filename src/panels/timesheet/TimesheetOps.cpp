#include "panels/timesheet/TimesheetOps.h"

#include "core/Document.h"

#include <QCoreApplication>
#include <QRegularExpression>

#include <algorithm>
#include <cmath>

namespace wp {

namespace {
QString tr(const char *s)
{
    return QCoreApplication::translate("wp::Timesheet", s);
}
} // namespace

int SheetGeometry::frameAtY(int y, int frames) const
{
    if (y < 0)
        return -1;
    const int sh = sheetHeight();
    const int sheet = y / sh;
    const int within = y % sh;
    if (within < sheetHeaderHeight)
        return -1;
    const int row = (within - sheetHeaderHeight) / rowHeight;
    const int frame = sheet * framesPerSheet + row;
    return frame < frames && row < framesPerSheet ? frame : -2;
}

QVector<double> chartTicks(int count, ChartSpacing spacing, const QVector<double> &custom)
{
    QVector<double> out;
    if (spacing == ChartSpacing::Custom) {
        for (double v : custom)
            if (v > 0.0 && v < 1.0)
                out.push_back(v);
        std::sort(out.begin(), out.end());
        return out;
    }
    count = std::clamp(count, 0, 32);
    for (int i = 1; i <= count; ++i) {
        const double p = double(i) / (count + 1);
        switch (spacing) {
        case ChartSpacing::EaseIn: // slow out of the key: in-betweens crowd the start
            out.push_back(p * p);
            break;
        case ChartSpacing::EaseOut: // slow into the next key
            out.push_back(1.0 - (1.0 - p) * (1.0 - p));
            break;
        default:
            out.push_back(p);
        }
    }
    return out;
}

QVector<double> parseTicks(const QString &text)
{
    QVector<double> out;
    const QStringList parts
        = text.split(QRegularExpression(QStringLiteral("[\\s,;]+")), Qt::SkipEmptyParts);
    for (const QString &p : parts) {
        bool ok = false;
        const double v = p.toDouble(&ok);
        if (ok && v > 0.0 && v < 1.0)
            out.push_back(v);
    }
    std::sort(out.begin(), out.end());
    return out;
}

QStringList mouthShapes()
{
    return { QStringLiteral("閉"), QStringLiteral("中"), QStringLiteral("開"), QStringLiteral("A"),
        QStringLiteral("B"), QStringLiteral("C"), QStringLiteral("D"), QStringLiteral("E"),
        QStringLiteral("F"), QStringLiteral("G"), QStringLiteral("X") };
}

namespace timesheet {

namespace {

bool editable(const Layer *l)
{
    return l && l->isDrawingLayer() && !l->isEffectivelyLocked();
}

// Removes [from, to] from the dialogue list, trimming partially covered entries.
void carve(QVector<DialogueEntry> &list, int from, int to)
{
    QVector<DialogueEntry> out;
    for (const DialogueEntry &d : list) {
        if (d.end < from || d.start > to) {
            out.push_back(d);
            continue;
        }
        if (d.start < from) {
            DialogueEntry a = d;
            a.end = from - 1;
            out.push_back(a);
        }
        if (d.end > to) {
            DialogueEntry b = d;
            b.start = to + 1;
            b.uid = newUid();
            out.push_back(b);
        }
    }
    list = out;
}

} // namespace

bool validDrawingName(const QString &name)
{
    static const QRegularExpression re(QStringLiteral("^[A-Za-z0-9_.\\-]+$"));
    return re.match(name).hasMatch();
}

bool exposeNamed(Document *doc, Uid layer, int from, int to, const QString &rawName)
{
    const QString name = rawName.trimmed();
    Layer *l = doc->scene().findLayer(layer);
    if (!editable(l) || !validDrawingName(name) || from > to)
        return false;
    doc->beginMacro(tr("Expose Drawing"));
    if (!l->findDrawing(name)) {
        Drawing d;
        d.name = name;
        doc->setDrawing(layer, d, tr("New Drawing"));
    }
    doc->exposeDrawing(layer, from, to, name);
    doc->endMacro();
    return true;
}

int enterDrawing(Document *doc, Uid layer, int frame, const QString &name, int step)
{
    const int last = doc->scene().frameCount - 1;
    if (frame < 0 || frame > last)
        return -1;
    const int to = std::min(last, frame + std::max(1, step) - 1);
    if (!exposeNamed(doc, layer, frame, to, name))
        return -1;
    return std::min(to + 1, last);
}

void setCellNotes(Document *doc, Uid layer, int from, int to, const QString &text)
{
    Layer *l = doc->scene().findLayer(layer);
    if (!editable(l) || from > to)
        return;
    from = std::max(0, from);
    doc->modifyLayer(layer, text.isEmpty() ? tr("Clear Cell Notes") : tr("Set Mouth Shape"),
        [&](Layer &ly) {
            for (int f = from; f <= to; ++f) {
                if (text.isEmpty())
                    ly.cellNotes.remove(f);
                else
                    ly.cellNotes.insert(f, text);
            }
        });
}

bool addChart(Document *doc, Uid layer, int frame, int count, ChartSpacing spacing,
    const QVector<double> &custom)
{
    Layer *l = doc->scene().findLayer(layer);
    if (!editable(l))
        return false;
    const QString from = l->drawingNameAt(frame);
    if (from.isEmpty())
        return false;
    // Next different drawing after this hold.
    QString to;
    for (int f = l->exposureStart(frame) + l->exposureLength(frame); f < l->exposure.size(); ++f) {
        if (!l->exposure[f].isEmpty() && l->exposure[f] != from) {
            to = l->exposure[f];
            break;
        }
    }
    InbetweenChart chart;
    chart.fromDrawing = from;
    chart.toDrawing = to;
    chart.ticks = chartTicks(count, spacing, custom);
    if (chart.ticks.isEmpty())
        return false;
    doc->modifyLayer(layer, tr("Add In-between Chart"), [&](Layer &ly) {
        for (int i = 0; i < ly.charts.size(); ++i) {
            if (ly.charts[i].fromDrawing == from) {
                ly.charts.removeAt(i);
                break;
            }
        }
        ly.charts.push_back(chart);
    });
    return true;
}

void removeChart(Document *doc, Uid layer, const QString &fromDrawing)
{
    if (!doc->scene().findLayer(layer))
        return;
    doc->modifyLayer(layer, tr("Remove In-between Chart"), [&](Layer &ly) {
        for (int i = 0; i < ly.charts.size(); ++i)
            if (ly.charts[i].fromDrawing == fromDrawing) {
                ly.charts.removeAt(i);
                break;
            }
    });
}

void setDialogue(Document *doc, int from, int to, const QString &speaker, const QString &text)
{
    if (from > to || from < 0)
        return;
    if (speaker.isEmpty() && text.isEmpty()) {
        clearDialogue(doc, from, to);
        return;
    }
    doc->modifyTimesheet(tr("Edit Dialogue"), [&](Timesheet &ts) {
        carve(ts.dialogue, from, to);
        DialogueEntry e;
        e.uid = newUid();
        e.start = from;
        e.end = to;
        e.speaker = speaker;
        e.text = text;
        ts.dialogue.push_back(e);
        std::sort(ts.dialogue.begin(), ts.dialogue.end(),
            [](const DialogueEntry &a, const DialogueEntry &b) { return a.start < b.start; });
    });
}

void clearDialogue(Document *doc, int from, int to)
{
    if (from > to || from < 0)
        return;
    doc->modifyTimesheet(
        tr("Clear Dialogue"), [&](Timesheet &ts) { carve(ts.dialogue, from, to); });
}

void setNote(Document *doc, NoteColumn column, int from, int to, const QString &text)
{
    if (from > to || from < 0)
        return;
    doc->modifyTimesheet(tr("Edit Timesheet Note"), [&](Timesheet &ts) {
        QMap<int, QString> &m = column == NoteColumn::Camera ? ts.cameraNotes : ts.memos;
        for (int f = from; f <= to; ++f) {
            if (text.isEmpty())
                m.remove(f);
            else
                m.insert(f, text);
        }
    });
}

} // namespace timesheet
} // namespace wp
