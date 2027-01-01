#include "core/CelTiming.h"

#include "core/Commands.h"

#include <QSettings>

#include <algorithm>
#include <cmath>
#include <utility>

namespace wp::timing {
namespace {
    constexpr int maxFrames = 100000;
    const QString extendKey = QStringLiteral("timeline/extendOnDraw");

    bool editable(const Layer *l)
    {
        return l && l->isDrawingLayer() && !l->isEffectivelyLocked() && !l->selectionStore
            && l->fileSource.isEmpty();
    }

    // Sample whole cells, including blanks. A 2x stretch doubles every hold.
    QVector<QString> sampled(const QVector<QString> &src, int first, int count, int length)
    {
        QVector<QString> out;
        out.reserve(length);
        for (int i = 0; i < length; ++i)
            out.append(src.value(first + int(qint64(i) * count / length)));
        return out;
    }

    int mapped(qint64 frame, double ratio)
    {
        return int(std::clamp(std::round(double(frame) * ratio), 0., double(maxFrames)));
    }

    void remapNotes(QMap<int, QString> &notes, int first, int count, int length)
    {
        QMap<int, QString> result;
        for (auto it = notes.cbegin(); it != notes.cend(); ++it) {
            int f = it.key();
            if (f >= first + count)
                f += length - count;
            else if (f >= first)
                f = first + std::min(length - 1, mapped(f - first, double(length) / count));
            if (result.contains(f))
                result[f] += QLatin1Char('\n');
            result[f] += it.value();
        }
        notes = std::move(result);
    }

    template <class Channels> void remapKeys(Channels &channels, double ratio, int frames)
    {
        for (AnimatedValue &channel : channels) {
            if (channel.keys().isEmpty())
                continue;
            const auto keys = channel.keys();
            const auto base = channel.baseValue();
            channel.clearKeys();
            channel.setBaseValue(base);
            for (auto key : keys) {
                key.frame = std::min(frames - 1, mapped(key.frame, ratio));
                key.inHandle.rx() *= ratio;
                key.outHandle.rx() *= ratio;
                channel.setKey(key);
            }
            if (channel.step() > 1)
                channel.setStep(mapped(channel.step(), ratio));
        }
    }
}

bool extendOnDraw()
{
    return QSettings().value(extendKey, false).toBool();
}
void setExtendOnDraw(bool on)
{
    QSettings().setValue(extendKey, on);
}

int splitHolds(Document &doc, bool midpoints)
{
    const auto sel = doc.effectiveCellSelection();
    const QString label = midpoints ? QObject::tr("Split Holds at Midpoints")
                                    : QObject::tr("Split Hold at Playhead");
    int count = 0;
    for (Uid uid : sel.layers) {
        Layer *l = doc.scene().findLayer(uid);
        if (!editable(l))
            continue;
        auto exp = l->exposure;
        const int length = int(exp.size());
        const bool range = midpoints && sel.to > sel.from;
        const int first = range ? sel.from : 0, end = range ? std::min(length, sel.to + 1) : length;
        int added = 0;
        qint64 next = l->nextDrawingName().toLongLong();
        for (int a = first; a < end;) {
            int b = a + 1;
            while (b < end && exp[b] == exp[a])
                ++b;
            const auto *src = l->findDrawing(exp[a]);
            const int cut = midpoints ? a + (b - a + 1) / 2 : doc.currentFrame();
            if (src && !exp[a].isEmpty() && cut > a && cut < b && (a == 0 || exp[a - 1] != exp[a])
                && (b == length || exp[b] != exp[a])) {
                if (count++ == 0)
                    doc.beginMacro(label);
                Drawing copy = *src;
                do {
                    copy.name = QString::number(next++);
                } while (l->findDrawing(copy.name));
                if (midpoints)
                    copy.mark = DrawingMark::InBetween;
                copy.retake = false;
                copy.retakeRound = 0;
                doc.setDrawing(uid, copy, label);
                for (int f = cut; f < b; ++f)
                    exp[f] = copy.name;
                ++added;
            }
            a = b;
        }
        if (added)
            doc.setExposure(uid, exp, label);
    }
    if (count)
        doc.endMacro();
    return count;
}

QString stretch(Document &doc, CellSelection cells, int length)
{
    auto &scene = doc.scene();
    if (cells.isEmpty() || cells.to >= scene.frameCount || length < 1
        || length > maxFrames - cells.from)
        return QObject::tr("Select a valid range of drawing cells.");
    const int count = cells.to - cells.from + 1;
    if (count == length)
        return { };
    const auto label = QObject::tr("Stretch Cells");
    QMap<Uid, QVector<QString>> changes;
    int total = std::max(scene.frameCount, cells.from + length);
    for (Uid uid : cells.layers) {
        auto *l = scene.findLayer(uid);
        if (!editable(l))
            continue;
        auto exp = l->exposure.mid(0, cells.from);
        exp += sampled(l->exposure, cells.from, count, length);
        exp += l->exposure.mid(cells.to + 1);
        while (!exp.isEmpty() && exp.last().isEmpty())
            exp.removeLast();
        total = std::max(total, int(exp.size()));
        if (!l->cellNotes.isEmpty() && l->cellNotes.lastKey() > cells.to)
            total = std::max(total,
                int(std::min<qint64>(
                    maxFrames + 1, qint64(l->cellNotes.lastKey()) + 1 + length - count)));
        changes.insert(uid, std::move(exp));
    }
    if (changes.isEmpty())
        return QObject::tr("Select an unlocked drawing layer.");
    if (total > maxFrames)
        return QObject::tr("The shifted cells would exceed 100,000 frames.");
    doc.beginMacro(label);
    if (total != scene.frameCount)
        doc.setSceneSettings(scene.width, scene.height, scene.fps, total, scene.backgroundColor);
    for (auto it = changes.cbegin(); it != changes.cend(); ++it) {
        doc.setExposure(it.key(), it.value(), label);
        if (!scene.findLayer(it.key())->cellNotes.isEmpty())
            doc.modifyLayer(it.key(), label,
                [&](Layer &l) { remapNotes(l.cellNotes, cells.from, count, length); });
    }
    doc.endMacro();
    cells.to = cells.from + length - 1;
    doc.setCellSelection(cells);
    return { };
}

QString retime(Document &doc, int frames, double fps)
{
    auto &s = doc.scene();
    if (frames < 1 || frames > maxFrames || !std::isfinite(fps) || fps < 1 || fps > 120)
        return QObject::tr("Use 1 to 100,000 frames and 1 to 120 fps.");
    const int count = s.frameCount;
    if (frames == count) {
        if (fps != s.fps)
            doc.setSceneSettings(s.width, s.height, fps, frames, s.backgroundColor);
        return { };
    }
    const QString label = QObject::tr("Retime Timeline");
    const double ratio = double(frames) / count;
    const int playhead = doc.currentFrame();
    auto scale = [&](int f) { return std::min(frames - 1, mapped(f, ratio)); };
    const auto layers = s.layersInOrder();
    QMap<Uid, QVector<QString>> exposures;
    for (auto *l : layers)
        if (l->isDrawingLayer())
            exposures.insert(l->uid, sampled(l->exposure, 0, count, frames));
    doc.beginMacro(label);
    doc.setSceneSettings(s.width, s.height, fps, frames, s.backgroundColor);
    for (auto *l : layers) {
        if (l->isDrawingLayer())
            doc.setExposure(l->uid, exposures.value(l->uid), label);
        if (!l->cellNotes.isEmpty() || l->transform.isAnimated())
            doc.modifyLayer(l->uid, label, [&](Layer &layer) {
                remapKeys(layer.transform.channels, ratio, frames);
                for (LayerEffect &e : layer.effects)
                    remapKeys(e.tracks, ratio, frames);
                remapNotes(layer.cellNotes, 0, count, frames);
            });
    }
    doc.modifyCameraState(label, [&](CameraState &c) {
        remapKeys(c.move.channels, ratio, frames);
        for (CameraSetup &other : c.rig.others)
            remapKeys(other.move.channels, ratio, frames);
        camera::mapFrames(c.rig, scale);
    });
    auto shake = s.cameraShake;
    shake.startFrame = scale(shake.startFrame);
    if (shake.endFrame >= 0)
        shake.endFrame = std::max(
            shake.startFrame, std::min(frames, mapped(qint64(shake.endFrame) + 1, ratio)) - 1);
    doc.undoStack()->push(new SnapshotCommand<CameraShake>(
        label, s.cameraShake, shake, [&doc](const CameraShake &state) {
            doc.scene().cameraShake = state;
            doc.notifyCameraChanged();
        }));
    doc.modifyTimesheet(label, [&](Timesheet &sheet) {
        remapNotes(sheet.memos, 0, count, frames);
        remapNotes(sheet.cameraNotes, 0, count, frames);
        for (auto &entry : sheet.dialogue) {
            entry.start = scale(entry.start);
            entry.end
                = std::max(entry.start, std::min(frames, mapped(qint64(entry.end) + 1, ratio)) - 1);
        }
    });
    doc.endMacro();
    doc.setCellSelection({ });
    doc.setCurrentFrame(scale(playhead));
    return { };
}
} // namespace wp::timing
