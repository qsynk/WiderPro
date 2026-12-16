#include "panels/timesheet/TimesheetPaint.h"

#include <algorithm>

namespace wp {

QString secondsFramesLabel(int frame, int fps)
{
    const int per = std::max(1, fps);
    return QStringLiteral("%1+%2").arg(frame / per).arg(frame % per, 2, 10, QLatin1Char('0'));
}

void paintCelCell(QPainter &p, const Layer &layer, int frame, const QRect &cell,
    const SheetColors &colors, bool dimmed)
{
    p.save();
    const QString name = frame < layer.exposure.size() ? layer.exposure[frame] : QString();
    const QString prev = frame > 0 && frame - 1 < layer.exposure.size() ? layer.exposure[frame - 1]
                                                                         : QString();
    const int nameW = std::max(20, cell.width() - kCelChartWidth - kCelNoteWidth);
    const QRect nameRect(cell.left(), cell.top(), nameW, cell.height());
    const QColor ink = dimmed ? colors.dim : colors.text;

    QFont f = p.font();
    if (!name.isEmpty()) {
        if (frame == 0 || prev != name) {
            f.setBold(true);
            p.setFont(f);
            QColor c = ink;
            if (const Drawing *d = layer.findDrawing(name)) {
                if (d->mark == DrawingMark::Key)
                    c = colors.key;
                else if (d->mark == DrawingMark::Breakdown)
                    c = colors.breakdown;
                else if (d->mark == DrawingMark::InBetween)
                    c = colors.inbetween;
            }
            QString shown = name;
            if (const Drawing *d = layer.findDrawing(name); d && d->retake) {
                c = QColor(210, 40, 60); // Retake
                shown += QStringLiteral(" R");
            }
            p.setPen(c);
            p.drawText(nameRect.adjusted(6, 0, -2, 0), Qt::AlignVCenter | Qt::AlignLeft,
                p.fontMetrics().elidedText(shown, Qt::ElideRight, nameRect.width() - 8));
        } else {
            p.setPen(QPen(dimmed ? colors.dim : colors.hold, 1));
            const int x = nameRect.left() + nameW / 2;
            p.drawLine(x, cell.top(), x, cell.bottom() + 1);
        }
    } else if (!prev.isEmpty()) {
        // Empty (kara) cel after a drawing: crossed out.
        p.setPen(QPen(colors.dim, 1.4));
        const QPoint c = nameRect.center();
        const int r = std::max(2, std::min(cell.height() / 4, 4));
        p.drawLine(c.x() - r, c.y() - r, c.x() + r, c.y() + r);
        p.drawLine(c.x() - r, c.y() + r, c.x() + r, c.y() - r);
    }

    // Notes (mouth shapes...) in small type at the right.
    auto notes = layer.cellNotes.constFind(frame);
    if (notes != layer.cellNotes.constEnd()) {
        const QRect nr(cell.right() - kCelNoteWidth + 2, cell.top(), kCelNoteWidth - 4,
            cell.height());
        const auto before = layer.cellNotes.constFind(frame - 1);
        if (frame > 0 && before != layer.cellNotes.constEnd() && before.value() == notes.value()) {
            p.setPen(QPen(colors.dim, 1));
            p.drawLine(nr.center().x(), cell.top(), nr.center().x(), cell.bottom() + 1);
        } else {
            f.setBold(false);
            f.setPixelSize(std::max(7, int(f.pixelSize() > 0 ? f.pixelSize() * 0.9 : 9)));
            p.setFont(f);
            p.setPen(colors.accent);
            p.drawText(nr, Qt::AlignCenter,
                p.fontMetrics().elidedText(notes.value(), Qt::ElideRight, nr.width()));
        }
    }
    p.restore();
}

void paintChart(QPainter &p, const Layer &layer, const InbetweenChart &chart, int stripX,
    const std::function<QRect(int)> &rowRect, const SheetColors &colors, bool dimmed, double scale)
{
    const auto sc = [scale](double v) { return int(std::lround(v * scale)); };
    const int start = layer.exposure.indexOf(chart.fromDrawing);
    if (start < 0)
        return;
    int end = start + layer.exposureLength(start);
    bool hasNext = false;
    // The chart spans up to the next different drawing (or the end of the hold when there is none).
    for (int f = end; f < layer.exposure.size(); ++f) {
        if (!layer.exposure[f].isEmpty() && layer.exposure[f] != chart.fromDrawing) {
            end = f;
            hasNext = true;
            break;
        }
    }
    const QRect r0 = rowRect(start);
    const int top = r0.top() + sc(3);
    const int bottom = hasNext ? rowRect(end).top() + sc(3)
                                : rowRect(std::max(start, end - 1)).bottom() - sc(2);
    if (bottom - top < sc(8))
        return;
    const int x = stripX + sc(8);
    const QColor line = dimmed ? colors.dim : colors.accent;
    p.save();
    p.setPen(QPen(line, std::max(1, sc(1))));
    p.drawLine(x, top, x, bottom);
    p.drawLine(x - sc(4), top, x + sc(4), top); // key
    p.drawLine(x - sc(4), bottom, x + sc(4), bottom); // next key
    p.setBrush(colors.paper);
    for (double t : chart.ticks) {
        const int y = top + int(t * (bottom - top) + 0.5);
        p.drawEllipse(QPoint(x, y), sc(2), sc(2));
    }
    p.restore();
}

void paintDialogue(QPainter &p, const DialogueEntry &entry, int from, int to, int x, int w,
    const std::function<QRect(int)> &rowRect, const SheetColors &colors)
{
    if (from > to)
        return;
    const QRect top = rowRect(from);
    const QRect bottom = rowRect(to);
    const QRect box(x + 2, top.top() + 1, w - 5, bottom.bottom() - top.top() - 1);
    p.save();
    p.setPen(QPen(colors.dim, 1));
    p.setBrush(colors.dialogueFill);
    p.drawRoundedRect(box, 3, 3);

    // Speaker on the first row of the entry, text below it one character per frame.
    QFont f = p.font();
    const bool starts = from == entry.start;
    if (starts && !entry.speaker.isEmpty()) {
        f.setBold(true);
        p.setFont(f);
        p.setPen(colors.text);
        p.drawText(QRect(box.left() + 2, top.top(), box.width() - 4, top.height()), Qt::AlignCenter,
            p.fontMetrics().elidedText(entry.speaker, Qt::ElideRight, box.width() - 6));
    }
    f.setBold(false);
    p.setFont(f);
    p.setPen(colors.text);
    // Index of the first text row of this entry: one below the speaker row.
    const int textFirst = entry.start + (entry.speaker.isEmpty() ? 0 : 1);
    const int count = int(entry.text.size());
    for (int fr = std::max(from, textFirst); fr <= to; ++fr) {
        const int i = fr - textFirst;
        if (i >= count)
            break;
        const QRect r = rowRect(fr);
        p.drawText(QRect(box.left(), r.top(), box.width(), r.height()), Qt::AlignCenter,
            QString(entry.text.at(i)));
    }
    p.restore();
}

} // namespace wp
