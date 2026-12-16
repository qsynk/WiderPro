#include "core/CellOps.h"

#include <algorithm>

namespace wp {

namespace {
    // Small portable generator: std::shuffle / distributions differ between
    // standard libraries, and the shuffle has to be reproducible everywhere.
    struct Lcg {
        quint64 state;
        explicit Lcg(quint32 seed)
            : state(quint64(seed) * 6364136223846793005ULL + 1442695040888963407ULL)
        {
        }
        quint32 next()
        {
            state = state * 6364136223846793005ULL + 1442695040888963407ULL;
            return quint32(state >> 33);
        }
    };

    bool parseNumber(const QString &s, int *out)
    {
        bool ok = false;
        const int v = s.toInt(&ok);
        if (ok && out)
            *out = v;
        return ok;
    }
} // namespace

QVector<QString> applyCellOp(const QVector<QString> &exposure, int from, int to, CellOp op,
    const CellOpParams &params)
{
    const int total = int(exposure.size());
    from = std::max(0, from);
    to = std::min(to, total - 1);
    if (from > to)
        return exposure;
    QVector<QString> range = exposure.mid(from, to - from + 1);
    QVector<QString> out = range;
    switch (op) {
    case CellOp::Reverse:
        std::reverse(out.begin(), out.end());
        break;
    case CellOp::Random: {
        Lcg rng(params.seed);
        for (int i = int(out.size()) - 1; i > 0; --i)
            std::swap(out[i], out[int(rng.next() % quint32(i + 1))]);
        break;
    }
    case CellOp::Autoexpose: {
        QString hold;
        for (QString &cell : out) {
            if (cell.isEmpty())
                cell = hold;
            else
                hold = cell;
        }
        break;
    }
    case CellOp::RollUp:
        if (out.size() > 1)
            std::rotate(out.begin(), out.begin() + 1, out.end());
        break;
    case CellOp::RollDown:
        if (out.size() > 1)
            std::rotate(out.begin(), out.end() - 1, out.end());
        break;
    case CellOp::Each: {
        const int n = std::max(1, params.n);
        out.clear();
        for (int i = 0; i < range.size(); i += n)
            out.push_back(range[i]);
        break;
    }
    case CellOp::ResetStep: {
        out.clear();
        for (int i = 0; i < range.size(); ++i)
            if (i == 0 || range[i] != range[i - 1])
                out.push_back(range[i]);
        break;
    }
    }
    // Splice: the range may have changed length (Each, ResetStep): later cells follow.
    QVector<QString> result = exposure.mid(0, from);
    result += out;
    result += exposure.mid(to + 1);
    result.resize(total);
    return result;
}

QVector<QString> fillCellPattern(const QVector<QString> &exposure, int from, int to, int newTo,
    const std::function<bool(const QString &)> &hasDrawing)
{
    const int total = int(exposure.size());
    QVector<QString> out = exposure;
    if (from < 0 || to < from || to >= total)
        return out;
    newTo = std::min(newTo, total - 1);
    if (newTo < to) {
        for (int f = std::max(from, newTo + 1); f <= to; ++f)
            out[f].clear();
        return out;
    }
    const QVector<QString> pattern = exposure.mid(from, to - from + 1);
    // Consecutive numbers (distinct drawings 1 2 3, each held the same) continue the count.
    bool numeric = pattern.size() >= 2;
    int step = 0;
    for (int i = 0; i < pattern.size() && numeric; ++i) {
        int v = 0;
        if (!parseNumber(pattern[i], &v)) {
            numeric = false;
            break;
        }
        if (i > 0) {
            int prev = 0;
            parseNumber(pattern[i - 1], &prev);
            if (i == 1)
                step = v - prev;
            else if (v - prev != step)
                numeric = false;
        }
    }
    if (numeric && step == 0)
        numeric = false;
    int last = 0;
    if (numeric)
        parseNumber(pattern.last(), &last);
    for (int f = to + 1; f <= newTo; ++f) {
        if (numeric) {
            last += step;
            const QString name = QString::number(last);
            if (last > 0 && (!hasDrawing || hasDrawing(name))) {
                out[f] = name;
                continue;
            }
            numeric = false; // Ran out of drawings: repeat the pattern instead
        }
        out[f] = pattern[(f - from) % pattern.size()];
    }
    return out;
}

QVector<QString> rippleHold(const QVector<QString> &exposure, int frame, int newEnd)
{
    const int n = int(exposure.size());
    if (frame < 0 || frame >= n || exposure[frame].isEmpty())
        return exposure;
    const QString name = exposure[frame];
    int start = frame, end = frame;
    while (start > 0 && exposure[start - 1] == name)
        --start;
    while (end + 1 < n && exposure[end + 1] == name)
        ++end;
    newEnd = std::max(newEnd, start);
    QVector<QString> out = exposure;
    if (newEnd > end)
        out.insert(end + 1, newEnd - end, name);
    else if (newEnd < end)
        out.remove(newEnd + 1, end - newEnd);
    return out;
}

} // namespace wp
