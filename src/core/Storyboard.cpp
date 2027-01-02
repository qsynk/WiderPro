#include "core/Storyboard.h"

#include "core/Commands.h"
#include "core/Document.h"
#include "core/PageImport.h"
#include "core/Pages.h"
#include "core/SoundCut.h"
#include "render/Renderer.h"

#include <QCoreApplication>
#include <QFont>
#include <QFontMetricsF>
#include <QPageSize>
#include <QPainter>
#include <QPdfWriter>
#include <QSaveFile>

#include <algorithm>
#include <cmath>

namespace wp::storyboard {

namespace {

    constexpr int kTextId = 0x5342; // Typing merges

    QString tr(const char *s)
    {
        return QCoreApplication::translate("wp::Storyboard", s);
    }

    Scene *own(Document &doc, const QString &name)
    {
        Scene &scene = doc.scene();
        if (scene.timelineName == name)
            return &scene;
        const auto it = scene.otherTimelines.find(name);
        return it == scene.otherTimelines.end() ? nullptr : it->second.get();
    }

    QString &textOf(Scene &s, Text which)
    {
        return which == Text::Action ? s.shotAction : which == Text::Dialogue ? s.shotDialogue : s.pageNotes;
    }

    // Keys move `by` frames earlier; the value seen at `by` becomes the first.
    void cutStart(AnimatedValue &v, int by)
    {
        if (!v.isAnimated())
            return;
        AnimatedValue out = v;
        out.clearKeys();
        Keyframe first;
        first.value = v.valueAt(by);
        const QMap<int, Keyframe> keys = v.keys();
        auto before = keys.upperBound(by);
        if (before != keys.begin())
            first.interp = std::prev(before).value().interp;
        out.setKey(first);
        for (Keyframe k : keys) {
            if (k.frame <= by)
                continue;
            k.frame -= by;
            out.setKey(k);
        }
        out.updateAutoTangents();
        v = out;
    }

    void cutStart(Layer &layer, int by)
    {
        for (AnimatedValue &v : layer.transform.channels)
            cutStart(v, by);
        for (LayerEffect &e : layer.effects)
            for (AnimatedValue &v : e.tracks)
                cutStart(v, by);
        if (layer.isDrawingLayer())
            layer.exposure = layer.exposure.mid(by);
        if (layer.type == LayerType::Instance) {
            SymbolInstance &i = layer.instance;
            i.first += int(std::floor(by * i.speed + 1e-6));
            if (!i.keys.isEmpty()) {
                const int shown = i.localFrame(by, 100000);
                QMap<int, int> keys { { 0, shown } };
                for (auto it = i.keys.cbegin(); it != i.keys.cend(); ++it)
                    if (it.key() > by)
                        keys.insert(it.key() - by, it.value());
                i.keys = keys;
            }
        }
        for (auto &child : layer.children)
            cutStart(*child, by);
    }

    bool sameCamera(const Scene &a, const Scene &b)
    {
        for (int f = 0; f < b.frameCount; ++f)
            if (a.cameraMatrixAt(a.frameCount - 1) != b.cameraMatrixAt(f))
                return false;
        return true;
    }

} // namespace

QStringList shots(const Document &doc)
{
    return doc.pages();
}

const Scene *shot(const Document &doc, const QString &name)
{
    return pages::find(doc.scene(), name);
}

bool setText(Document &doc, const QString &name, Text which, const QString &text)
{
    Scene *s = own(doc, name);
    const QString value = text.left(20000);
    if (!s || textOf(*s, which) == value)
        return false;
    Document *d = &doc;
    doc.undoStack()->push(new SnapshotCommand<QString>(
        tr("Shot Text"), textOf(*s, which), value,
        [d, name, which](const QString &v) {
            if (Scene *scene = own(*d, name))
                textOf(*scene, which) = v;
            d->notifySceneSettingsChanged();
        },
        kTextId + int(which), name));
    return true;
}

bool setLength(Document &doc, const QString &name, int frames)
{
    frames = std::clamp(frames, 1, 100000);
    Scene *s = own(doc, name);
    if (!s || s->frameCount == frames)
        return false;
    if (s == &doc.scene()) {
        doc.setSceneSettings(s->width, s->height, s->fps, frames, s->backgroundColor);
        return true;
    }
    const QString here = doc.scene().timelineName;
    doc.beginMacro(tr("Shot Length"));
    doc.switchTimeline(name);
    const Scene &open = doc.scene();
    doc.setSceneSettings(open.width, open.height, open.fps, frames, open.backgroundColor);
    doc.switchTimeline(here);
    doc.endMacro();
    return true;
}

bool split(Document &doc, int frame)
{
    const int length = doc.scene().frameCount;
    if (frame < 1 || frame >= length || doc.scene().symbol)
        return false;
    const int index = doc.currentPage();
    const SoundTracks sound = doc.scene().sound;
    const double fps = doc.scene().fps;
    const qint64 cut = soundSample(frame, fps);
    doc.beginMacro(tr("Split Shot"));
    if (!doc.addPage(index, true)) {
        doc.endMacro();
        return false;
    }
    // The copy, now open, loses what came before.
    const QString second = doc.scene().timelineName;
    std::vector<std::unique_ptr<Layer>> trimmed;
    for (const auto &child : doc.scene().root->children) {
        auto copy = child->clone(false);
        cutStart(*copy, frame);
        trimmed.push_back(std::move(copy));
    }
    const Uid root = doc.scene().root->uid;
    while (!doc.scene().root->children.empty())
        doc.removeLayer(doc.scene().root->children.front()->uid);
    const Scene &s = doc.scene();
    doc.setSceneSettings(s.width, s.height, s.fps, length - frame, s.backgroundColor);
    int at = 0;
    for (auto &layer : trimmed)
        doc.insertLayer(std::move(layer), root, at++, tr("Split Shot"));
    doc.modifyCameraState(tr("Split Shot"), [frame](CameraState &state) {
        for (AnimatedValue &v : state.move.channels)
            cutStart(v, frame);
        for (CameraSetup &other : state.rig.others)
            for (AnimatedValue &v : other.move.channels)
                cutStart(v, frame);
    });
    // The second half keeps what sounds past its end too: it may get longer.
    doc.setSound(soundBetween(sound, cut, soundSample(100000000, fps)), tr("Split Shot"));
    doc.switchTimeline(pages::names(doc.scene()).value(index));
    doc.setSound(soundBetween(sound, 0, cut), tr("Split Shot"));
    const Scene &first = doc.scene();
    doc.setSceneSettings(first.width, first.height, first.fps, frame, first.backgroundColor);
    doc.switchTimeline(second);
    doc.endMacro();
    return true;
}

bool join(Document &doc, int index, QString *error)
{
    const auto fail = [error](const QString &why) {
        if (error)
            *error = why;
        return false;
    };
    const QStringList all = shots(doc);
    if (index < 0 || index + 1 >= all.size())
        return fail(tr("There is no shot after this one."));
    const Scene *a = shot(doc, all[index]);
    const Scene *b = shot(doc, all[index + 1]);
    if (!a || !b)
        return fail(tr("There is no shot after this one."));
    if (!sameCamera(*a, *b))
        return fail(tr("The camera of the two shots differs; joined, one of them would be framed wrongly."));
    const int first = a->frameCount, total = first + b->frameCount;
    const QString nameB = all[index + 1];

    auto group = std::make_unique<Layer>(LayerType::Group, nameB);
    group->uid = newUid();
    group->blend = BlendMode::PassThrough;
    for (const auto &child : b->root->children)
        group->addChild(child->clone(true));
    pageimport::onFrames(*group, first, total, total);
    const QString action = b->shotAction, dialogue = b->shotDialogue, notes = b->pageNotes;
    const PaletteList colours = b->palettes;
    SoundTracks sound = soundBetween(a->sound, 0, soundSample(first, a->fps));
    appendSound(sound, b->sound, soundSample(first, a->fps));

    doc.beginMacro(tr("Join Shots"));
    doc.goToPage(index);
    doc.modifyPalettes(tr("Merge Palettes"), [&](PaletteList &list) { pageimport::mergePalettes(list, colours); });
    const Scene &s = doc.scene();
    doc.setSceneSettings(s.width, s.height, s.fps, total, s.backgroundColor);
    // The layers of the first shot end where it ended.
    QVector<Uid> mine;
    for (const auto &child : doc.scene().root->children)
        mine << child->uid;
    for (Uid uid : std::as_const(mine)) {
        auto copy = doc.scene().findLayer(uid)->clone(false);
        pageimport::onFrames(*copy, 0, first, total);
        const int at = doc.scene().findLayer(uid)->indexInParent();
        const Uid root = doc.scene().root->uid;
        doc.removeLayer(uid);
        doc.insertLayer(std::move(copy), root, at, tr("Join Shots"));
    }
    doc.insertLayer(std::move(group), doc.scene().root->uid, 0, tr("Join Shots"));
    doc.setSound(sound, tr("Join Shots"));
    const QString nameA = doc.scene().timelineName;
    const auto append = [&](Text which, const QString &more) {
        QString text = textOf(doc.scene(), which);
        if (more.isEmpty())
            return;
        setText(doc, nameA, which, text.isEmpty() ? more : text + QLatin1Char('\n') + more);
    };
    append(Text::Action, action);
    append(Text::Dialogue, dialogue);
    append(Text::Notes, notes);
    doc.removePage(index + 1);
    doc.endMacro();
    return true;
}

bool cameraMove(const Scene &s, double scale, QPolygonF *from, QPolygonF *to)
{
    const QPolygonF frame(s.cameraRect());
    const QTransform out = s.cameraToOutput(0, scale);
    const QPolygonF a = out.map(s.cameraMatrixAt(0).map(frame));
    const QPolygonF b = out.map(s.cameraMatrixAt(s.frameCount - 1).map(frame));
    bool moved = false;
    for (int i = 0; i < a.size() && i < b.size(); ++i)
        moved = moved || QLineF(a[i], b[i]).length() > 1.0;
    if (moved && from && to) {
        *from = a;
        *to = b;
    }
    return moved;
}

Animatic::Animatic(const Document &doc)
{
    for (const QString &name : shots(doc)) {
        const Scene *s = storyboard::shot(doc, name);
        if (!s)
            continue;
        std::shared_ptr<Scene> copy(s->snapshotOfPage(0).release());
        // Every drawing of the shot, not only the first frame's.
        copy->root = s->root->clone(false);
        copy->root->stage = copy.get();
        copy->palettes = s->palettes;
        if (m_shots.isEmpty())
            m_fps = s->fps;
        m_starts << m_total;
        const qint64 begin = soundSample(m_total, m_fps);
        m_total += std::max(1, int(std::lround(s->frameCount * m_fps / s->fps)));
        appendSound(m_sound.sound,
            soundBetween(heardSound(s->sound), 0, soundSample(m_total, m_fps) - begin), begin);
        m_shots << copy;
    }
    m_sound.fps = m_fps;
    m_sound.frameCount = std::max(1, m_total);
}

int Animatic::shotAt(int frame) const
{
    const auto it = std::upper_bound(m_starts.begin(), m_starts.end(), frame);
    return std::max(0, int(it - m_starts.begin()) - 1);
}

QImage Animatic::frame(int index, const QSize &size) const
{
    QImage out(size, QImage::Format_RGB32);
    out.fill(Qt::black);
    if (m_shots.isEmpty())
        return out;
    const int i = shotAt(std::clamp(index, 0, m_total - 1));
    const Scene &s = *m_shots[i];
    const int local = std::min(s.frameCount - 1, int((index - m_starts[i]) * s.fps / m_fps));
    const double scale = std::min(double(size.width()) / s.width, double(size.height()) / s.height);
    const QImage picture = Renderer::renderFrame(s, local, std::max(0.01, scale));
    QPainter p(&out);
    p.drawImage((size.width() - picture.width()) / 2, (size.height() - picture.height()) / 2, picture);
    return out;
}

bool exportPdf(const Document &doc, const QString &path, Layout layout, QString *error)
{
    const auto fail = [error](const QString &why) {
        if (error)
            *error = why;
        return false;
    };
    const QStringList all = shots(doc);
    if (all.isEmpty())
        return fail(tr("There is nothing to export."));
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return fail(file.errorString());
    {
        QPdfWriter writer(&file);
        writer.setResolution(72);
        // A4 in points; the rows are read with the page upright.
        const bool upright = layout == Layout::Rows;
        const QSizeF page = upright ? QSizeF(595, 842) : QSizeF(842, 595);
        writer.setPageMargins(QMarginsF());
        writer.setPageSize(QPageSize(page, QPageSize::Point, QString(), QPageSize::ExactMatch));
        QPainter p;
        if (!p.begin(&writer))
            return fail(tr("The PDF could not be started."));
        const int columns = layout == Layout::Grid ? 3 : 1;
        const int rows = layout == Layout::Grid ? 2 : layout == Layout::Rows ? 4 : 1;
        const double margin = 30, gap = 14;
        const double w = (page.width() - 2 * margin - (columns - 1) * gap) / columns;
        const double h = (page.height() - 2 * margin - (rows - 1) * gap) / rows;
        QFont font;
        font.setPixelSize(layout == Layout::Large ? 14 : 9);
        QFont bold = font;
        bold.setBold(true);
        for (int i = 0; i < all.size(); ++i) {
            const Scene &s = *shot(doc, all[i]);
            const int cell = i % (columns * rows);
            if (i && cell == 0)
                writer.newPage();
            const QRectF box(margin + (cell % columns) * (w + gap), margin + (cell / columns) * (h + gap), w, h);
            const double pictureWidth = layout == Layout::Rows ? w * 0.48 : w;
            const double pictureRoom = layout == Layout::Rows ? h : h * (layout == Layout::Large ? 0.8 : 0.62);
            const double scale = std::min(pictureWidth / s.width, pictureRoom / s.height);
            const QRectF picture(box.topLeft(), QSizeF(s.width * scale, s.height * scale));
            // Twice the points of the picture, so that it is sharp in print.
            p.drawImage(picture, Renderer::renderFrame(s, 0, std::min(1.0, scale * 2.5)));
            p.setPen(QPen(Qt::black, 0.6));
            p.setBrush(Qt::NoBrush);
            p.drawRect(picture);
            QPolygonF from, to;
            if (cameraMove(s, scale, &from, &to)) {
                p.save();
                p.setClipRect(picture);
                p.translate(picture.topLeft());
                p.setPen(QPen(QColor(210, 40, 40), 1));
                to << to.first();
                p.drawPolyline(to);
                p.drawLine(from.boundingRect().center(), to.boundingRect().center());
                p.restore();
            }
            const QRectF text = layout == Layout::Rows
                ? box.adjusted(pictureWidth + gap, 0, 0, 0)
                : box.adjusted(0, picture.height() + 4, 0, 0);
            double y = text.top();
            const auto write = [&](const QFont &f, const QString &what) {
                if (what.trimmed().isEmpty() || y >= text.bottom())
                    return;
                p.setFont(f);
                QRectF used;
                p.drawText(QRectF(text.left(), y, text.width(), text.bottom() - y),
                    Qt::TextWordWrap | Qt::AlignTop, what.trimmed(), &used);
                y = used.bottom() + 3;
            };
            p.setPen(Qt::black);
            write(bold, tr("%1. %2   %3 s").arg(i + 1).arg(all[i]).arg(s.frameCount / s.fps, 0, 'f', 1));
            write(font, s.shotAction);
            if (!s.shotDialogue.trimmed().isEmpty())
                write(font, tr("Says: %1").arg(s.shotDialogue.trimmed()));
            write(font, s.pageNotes);
        }
    }
    if (!file.commit())
        return fail(file.errorString());
    return true;
}

} // namespace wp::storyboard
