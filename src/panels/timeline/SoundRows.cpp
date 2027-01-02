#include "panels/timeline/SoundRows.h"

#include "app/Theme.h"
#include "app/sound/SoundFiles.h"
#include "core/Document.h"
#include "panels/timeline/TimelinePanel.h"
#include "widerpro_rs.h"
#include "widgets/kit/InlineEdit.h"
#include "widgets/kit/Kit.h"
#include "widgets/kit/Panel.h"

#include <QContextMenuEvent>
#include <QDropEvent>
#include <QKeyEvent>
#include <QMainWindow>
#include <QMenu>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QUrl>

#include <algorithm>
#include <cmath>
#include <utility>

namespace wp {
SoundRows::SoundRows(TimelineView *view, Document *doc)
    : QObject(view)
    , m_view(view)
    , m_doc(doc)
{
    view->setAcceptDrops(true);
    view->installEventFilter(this);
    auto reset = [this] {
        m_track = m_clip = -1;
        m_drag = Drag::None;
        m_preview = { };
        m_view->update();
    };
    connect(doc, &Document::soundChanged, this, reset);
    connect(doc, &Document::documentReset, this, [this, reset] {
        reset();
        m_copy.reset();
    });
    connect(doc, &QObject::destroyed, this, [this] { m_doc = nullptr; });
}

int SoundRows::count() const
{
    return m_doc && m_doc->scene().kind == ProjectKind::Animation ? int(m_doc->scene().sound.size())
                                                                  : 0;
}

int SoundRows::x(qint64 sample) const
{
    const double offset = double(sample) * m_doc->scene().fps * m_view->frameWidth() / soundRate;
    return m_view->cellRect(0, 0).left() + int(std::round(std::min(1.e9, offset)));
}
qint64 SoundRows::time(int pixel) const
{
    return std::llround(double(pixel - m_view->cellRect(0, 0).left()) * soundRate
        / (m_view->frameWidth() * m_doc->scene().fps));
}
QRect SoundRows::row(int i) const
{
    const auto cell = m_view->cellRect(m_view->rowCount() + i, 0);
    return { 0, cell.y(), m_view->gridViewport().right() + 1, cell.height() - 1 };
}
void SoundRows::paint(QPainter &p) const
{
    if (!count())
        return;
    const auto grid = m_view->gridViewport();
    const auto &col = Theme::colors();
    const int w = kit::px(21);
    const int first = std::max(0, (grid.top() - row(0).top()) / m_view->rowHeight());
    const auto &tracks = m_doc->scene().sound;
    const bool solo
        = std::any_of(tracks.cbegin(), tracks.cend(), [](const auto &t) { return t.solo; });
    p.save();
    p.setClipRect(grid.united(m_view->treeViewport()), Qt::IntersectClip);
    for (int i = first; i < count(); ++i) {
        const auto rect = row(i);
        if (rect.top() > grid.bottom())
            break;
        const auto &track = m_doc->scene().sound.at(i);
        p.fillRect(rect, col.panel);
        p.setPen(col.text);
        const auto name = rect.adjusted(kit::px(6), 0, 0, 0)
                              .intersected(QRect(0, rect.y(), grid.left() - 2 * w, rect.height()));
        p.drawText(name, Qt::AlignVCenter,
            p.fontMetrics().elidedText(track.name, Qt::ElideRight, name.width()));
        for (int j = 0; j < 2; ++j) {
            const QRect b(grid.left() - (2 - j) * w, rect.top(), w, rect.height());
            bool on = j ? track.solo : track.mute;
            if (on)
                p.fillRect(b, kit::selected());
            p.setPen(on ? kit::rowText(true) : col.textDim);
            p.drawText(b, Qt::AlignCenter, j ? tr("S") : tr("M"));
        }
        p.save();
        p.setClipRect(grid, Qt::IntersectClip);
        for (int j = 0; j < track.clips.size(); ++j) {
            const bool selected = m_track == i && m_clip == j;
            const auto &c = selected && m_drag != Drag::None ? m_preview : track.clips[j];
            const int l = x(c.start), r = std::max(l + 1, x(c.end()));
            const int a = std::max(grid.left(), l), b = std::min(grid.right() + 1, r);
            if (b <= a)
                continue;
            const QRect block(a, rect.top() + 1, b - a, rect.height() - 2);
            p.fillRect(block, selected ? kit::selected() : kit::track());
            const int mid = block.center().y();
            const double scale = double(block.height() - 4) / 65536;
            const bool silent = track.mute || (solo && !track.solo);
            const auto ink = silent ? col.textDim : (selected ? kit::rowText(true) : col.accent);
            auto peakInk = ink;
            peakInk.setAlpha(132);
            for (int k = a; k < b; ++k) {
                auto from = std::clamp(c.in + time(k) - c.start, c.in, c.out - 1);
                auto to = std::clamp(c.in + time(k + 1) - c.start, from + 1, c.out);
                const auto peak
                    = wp_sound_peak(c.source->audio.get(), uint64_t(from), uint64_t(to));
                p.setPen(peakInk);
                p.drawLine(k, mid - int(peak.high * scale), k, mid - int(peak.low * scale));
                p.setPen(ink);
                p.drawLine(k, mid - int(peak.rms * scale), k, mid + int(peak.rms * scale));
            }
            p.setPen(ink);
            const int h = kit::px(4);
            const int left = x(c.start + c.fadeIn - c.fadeInOffset);
            const int right = x(c.end() - c.fadeOut + c.fadeOutOffset);
            p.save();
            p.setClipRect(block, Qt::IntersectClip);
            p.drawLine(x(c.start - c.fadeInOffset), block.bottom(), left, block.top());
            p.drawLine(right, block.top(), x(c.end() + c.fadeOutOffset) - 1, block.bottom());
            for (int pos : { left, right })
                p.fillRect(QRect(pos - h, block.top(), 2 * h, h), ink);
            if (!c.keys.isEmpty()) {
                // Show the gain envelope in source time so it follows a trim.
                const auto y = [&](int gain) {
                    return block.bottom() - int(block.height() * std::min(gain, 2000) / 2000.);
                };
                const auto &keys = c.keys;
                auto key = std::lower_bound(keys.begin(), keys.end(), c.in + time(a) - c.start,
                    [](const SoundKey &k, qint64 sample) { return k.at < sample; });
                if (key != keys.begin())
                    --key;
                QPoint prev(a, y(key->gain));
                p.setPen(col.keyframe);
                for (; key != keys.end() && prev.x() < b; ++key) {
                    const QPoint next(x(c.start + key->at - c.in), y(key->gain));
                    p.drawLine(prev, next);
                    p.fillRect(QRect(next.x() - h / 2, next.y() - h / 2, h, h), col.keyframe);
                    prev = next;
                }
                if (prev.x() < b)
                    p.drawLine(prev, QPoint(b, prev.y()));
            }
            p.restore();
        }
        p.setPen(col.accent);
        for (int f : { m_doc->currentFrame(), m_doc->currentFrame() + 1 }) {
            int px = m_view->cellRect(0, f).x();
            p.drawLine(px, rect.top(), px, rect.bottom());
        }
        p.restore();
    }
    p.restore();
}

void SoundRows::copy()
{
    if (m_clip >= 0)
        m_copy = m_doc->scene().sound.at(m_track).clips.at(m_clip);
}
void SoundRows::paste()
{
    if (!m_copy || m_track < 0)
        return;
    auto tracks = m_doc->scene().sound;
    auto c = *m_copy;
    c.start = soundSample(m_doc->currentFrame(), m_doc->scene().fps);
    tracks[m_track].clips.append(c);
    m_doc->setSound(tracks, tr("Paste Sound"));
}
void SoundRows::remove()
{
    if (m_clip < 0)
        return;
    auto tracks = m_doc->scene().sound;
    tracks[m_track].clips.removeAt(m_clip);
    m_doc->setSound(tracks, tr("Delete Sound"));
}
void SoundRows::split()
{
    if (m_clip < 0)
        return;
    auto tracks = m_doc->scene().sound;
    auto &clips = tracks[m_track].clips;
    auto &c = clips[m_clip];
    auto cut = soundSample(m_doc->currentFrame(), m_doc->scene().fps);
    if (cut <= c.start || cut >= c.end())
        return;
    auto tail = c;
    // Keep the original envelope on both sides, even inside a ramp.
    tail.fadeInOffset += cut - c.start;
    if (tail.fadeInOffset >= tail.fadeIn)
        tail.fadeInOffset = tail.fadeIn = 0;
    c.fadeOutOffset += c.end() - cut;
    if (c.fadeOutOffset >= c.fadeOut)
        c.fadeOutOffset = c.fadeOut = 0;
    tail.start = cut;
    tail.in = c.out = c.in + cut - c.start;
    clips.insert(m_clip + 1, tail);
    m_doc->setSound(tracks, tr("Split Sound"));
}
void SoundRows::rename()
{
    const int index = m_track;
    auto tracks = m_doc->scene().sound;
    auto area = row(index);
    area.setWidth(m_view->treeWidth());
    kit::InlineEdit::open(
        m_view, area, tracks[index].name, [this, tracks, index](const QString &text) mutable {
            if (!m_doc || tracks != m_doc->scene().sound || text.trimmed().isEmpty())
                return;
            tracks[index].name = text.trimmed();
            m_doc->setSound(tracks, tr("Rename Sound Track"));
        });
}
void SoundRows::volume(Level level)
{
    auto tracks = m_doc->scene().sound;
    const int i = m_track, j = m_clip;
    auto &track = tracks[i];
    const auto sample = soundSample(m_doc->currentFrame(), m_doc->scene().fps);
    int gain = track.gain;
    QString label = tr("Track volume");
    if (level != Level::Track) {
        const auto &clip = track.clips[j];
        gain = clip.gain;
        label = tr("Clip volume");
        if (level == Level::Key) {
            label = tr("Volume key");
            gain = 1000;
            for (const auto &key : clip.keys) {
                if (key.at > clip.in + sample - clip.start)
                    break;
                gain = key.gain;
            }
        }
    }
    auto *card = new kit::Card(m_view->window());
    connect(card, &kit::Card::closed, card, &QObject::deleteLater);
    connect(m_doc, &Document::documentReset, card, &kit::Card::dismiss);
    auto *bar = new kit::SliderBar(label, 0, 400, gain / 10., 1);
    bar->setSuffix("%");
    bar->setMinimumWidth(kit::px(210));
    card->setContent(bar);
    connect(bar, &kit::SliderBar::editingFinished, this,
        [this, tracks, i, j, bar, level, sample, card]() mutable {
            if (!m_doc || tracks != m_doc->scene().sound)
                return;
            const int value = qRound(bar->value() * 10);
            auto &row = tracks[i];
            if (level == Level::Track)
                row.gain = value;
            else if (level == Level::Clip)
                row.clips[j].gain = value;
            else {
                auto &clip = row.clips[j];
                const auto at = clip.in + sample - clip.start;
                auto &curve = clip.keys;
                auto it = std::lower_bound(curve.begin(), curve.end(), at,
                    [](const SoundKey &k, qint64 pos) { return k.at < pos; });
                if (it != curve.end() && it->at == at)
                    it->gain = value;
                else
                    curve.insert(it, SoundKey { at, value });
            }
            m_doc->setSound(tracks, tr("Sound Volume"));
            card->dismiss();
        });
    card->openAt(QRect(m_view->mapTo(m_view->window(), row(i).topLeft()),
                     QSize(m_view->treeWidth(), row(i).height())),
        Qt::TopEdge);
}
void SoundRows::menu(QPoint pos)
{
    auto *menu = new QMenu(m_view);
    menu->setObjectName("soundMenu");
    menu->setAttribute(Qt::WA_DeleteOnClose);
    connect(m_doc, &Document::soundChanged, menu, &QMenu::close);
    connect(m_doc, &Document::documentReset, menu, &QMenu::close);
    if (m_clip >= 0) {
        const auto &c = m_doc->scene().sound.at(m_track).clips.at(m_clip);
        const auto sample = soundSample(m_doc->currentFrame(), m_doc->scene().fps);
        menu->addAction(tr("Split at Playhead"), this, &SoundRows::split)
            ->setEnabled(sample > c.start && sample < c.end());
        menu->addAction(tr("Volume Key at Playhead…"), this, [this] { volume(Level::Key); })
            ->setEnabled(sample >= c.start && sample < c.end());
        if (!c.keys.isEmpty()) {
            menu->addAction(tr("Clear Volume Keys"), this, [this] {
                auto tracks = m_doc->scene().sound;
                tracks[m_track].clips[m_clip].keys.clear();
                m_doc->setSound(tracks, tr("Clear Volume Keys"));
            });
        }
        menu->addAction(tr("Clip Volume…"), this, [this] { volume(Level::Clip); });
        menu->addAction(tr("Copy"), this, &SoundRows::copy);
        menu->addAction(tr("Delete Clip"), this, &SoundRows::remove);
    }
    menu->addAction(tr("Paste at Playhead"), this, &SoundRows::paste)->setEnabled(bool(m_copy));
    menu->addSeparator();
    menu->addAction(tr("Rename Track"), this, &SoundRows::rename);
    menu->addAction(tr("Track Volume…"), this, [this] { volume(Level::Track); });
    for (bool solo : { false, true }) {
        const auto &t = m_doc->scene().sound.at(m_track);
        auto *act = menu->addAction(solo ? tr("Solo") : tr("Mute"), this, [this, solo] {
            auto tracks = m_doc->scene().sound;
            auto &t = tracks[m_track];
            auto &on = solo ? t.solo : t.mute;
            on = !on;
            m_doc->setSound(tracks, solo ? tr("Solo Track") : tr("Mute Track"));
        });
        act->setCheckable(true);
        act->setChecked(solo ? t.solo : t.mute);
    }
    menu->addAction(tr("Delete Track"), this, [this] {
        auto tracks = m_doc->scene().sound;
        tracks.removeAt(m_track);
        m_doc->setSound(tracks, tr("Delete Sound Track"));
    });
    menu->popup(m_view->mapToGlobal(pos));
}

void SoundRows::press(QMouseEvent *e)
{
    const auto pos = e->position().toPoint();
    m_view->setFocus();
    const int left = m_view->gridViewport().left();
    const auto &s = m_doc->scene();
    const auto &track = s.sound[m_track];
    m_clip = -1;
    if (pos.x() < left) {
        if (e->button() == Qt::LeftButton) {
            const int w = kit::px(21);
            if (pos.x() >= left - 2 * w) {
                auto tracks = s.sound;
                auto &t = tracks[m_track];
                auto &on = pos.x() >= left - w ? t.solo : t.mute;
                on = !on;
                m_doc->setSound(tracks, tr("Change Sound Track"));
            } else if (e->type() == QEvent::MouseButtonDblClick)
                rename();
        }
        return;
    }
    for (int j = int(track.clips.size()) - 1; j >= 0; --j) {
        const auto &c = track.clips[j];
        const int l = x(c.start), r = std::max(l + 1, x(c.end()));
        if (pos.x() < l || pos.x() >= r)
            continue;
        m_clip = j;
        if (e->button() != Qt::LeftButton)
            return;
        m_press = pos.x();
        m_preview = c;
        const bool top = pos.y() - row(m_track).y() < kit::px(9);
        const int edge = kit::px(6);
        if (top && std::abs(pos.x() - x(c.start + c.fadeIn - c.fadeInOffset)) <= edge)
            m_drag = Drag::In;
        else if (top && std::abs(pos.x() - x(c.end() - c.fadeOut + c.fadeOutOffset)) <= edge)
            m_drag = Drag::Out;
        else if (pos.x() - l < std::min(edge, (r - l) / 3))
            m_drag = Drag::Left;
        else if (r - pos.x() <= std::min(edge, (r - l) / 3))
            m_drag = Drag::Right;
        else
            m_drag = Drag::Move;
        m_snap.clear();
        for (const auto &flag : s.marks.flags)
            m_snap.append(flag.frame);
        if (auto *layer = m_doc->currentLayer())
            m_snap.append(layer->transform.keyFrames());
        m_snap.append(s.camera.keyFrames());
        return;
    }
    if (e->button() == Qt::LeftButton)
        m_doc->setCurrentFrame(int(time(pos.x()) * s.fps / soundRate));
}

void SoundRows::move(int pixel)
{
    const auto &s = m_doc->scene();
    const auto &old = s.sound[m_track].clips[m_clip];
    auto &c = m_preview;
    c = old;
    const double fps = s.fps;
    const auto anchor = m_drag == Drag::Right ? old.end() : old.start;
    double frame = anchor * fps / soundRate + double(pixel - m_press) / m_view->frameWidth();
    double best = kit::px(6);
    const double raw = frame;
    for (int key : std::as_const(m_snap)) {
        const auto dist = std::abs(raw - key) * m_view->frameWidth();
        if (dist < best) {
            frame = key;
            best = dist;
        }
    }
    const qint64 at = soundSample(std::max(0, qRound(frame)), fps);
    switch (m_drag) {
    case Drag::Move:
        c.start = std::min(at, soundSample(s.frameCount - 1, fps));
        break;
    case Drag::Left: {
        const auto delta = std::clamp(at - c.start, -std::min(c.start, c.in), c.out - c.in - 1);
        c.start += delta;
        c.in += delta;
        c.fadeInOffset = 0;
        c.fadeIn = std::min(c.fadeIn, c.out - c.in);
        break;
    }
    case Drag::Right:
        c.out = std::clamp(c.in + at - c.start, c.in + 1, c.source->samples);
        c.fadeOutOffset = 0;
        c.fadeOut = std::min(c.fadeOut, c.out - c.in);
        break;
    case Drag::In:
        c.fadeInOffset = 0;
        c.fadeIn = std::clamp(time(pixel) - c.start, 0LL, c.out - c.in);
        break;
    case Drag::Out:
        c.fadeOutOffset = 0;
        c.fadeOut = std::clamp(c.end() - time(pixel), 0LL, c.out - c.in);
        break;
    default:
        break;
    }
    m_view->update();
}

bool SoundRows::eventFilter(QObject *, QEvent *event)
{
    if (!m_doc || m_doc->scene().kind != ProjectKind::Animation)
        return false;
    const auto type = event->type();
    if (type == QEvent::DragEnter || type == QEvent::DragMove || type == QEvent::Drop) {
        auto *e = static_cast<QDropEvent *>(event);
        for (const auto &url : e->mimeData()->urls()) {
            if (!url.isLocalFile() || !isSoundFile(url.toLocalFile()))
                continue;
            if (type == QEvent::Drop) {
                auto f = int(time(int(e->position().x())) * m_doc->scene().fps / soundRate);
                importSound(m_doc, qobject_cast<QMainWindow *>(m_view->window()), url.toLocalFile(),
                    std::clamp(f, 0, m_doc->scene().frameCount - 1));
            }
            e->setDropAction(Qt::CopyAction);
            e->accept();
            return true;
        }
    }
    if (!count())
        return false;
    if (m_drag != Drag::None && type == QEvent::MouseMove) {
        move(int(static_cast<QMouseEvent *>(event)->position().x()));
        return true;
    }
    if (m_drag != Drag::None && type == QEvent::MouseButtonRelease) {
        auto tracks = m_doc->scene().sound;
        tracks[m_track].clips[m_clip] = m_preview;
        m_drag = Drag::None;
        m_doc->setSound(tracks, tr("Edit Sound Clip"));
        m_view->update();
        return true;
    }
    if (type == QEvent::MouseButtonPress || type == QEvent::MouseButtonDblClick) {
        if (m_drag != Drag::None)
            return true;
        auto *e = static_cast<QMouseEvent *>(event);
        const auto pos = e->position().toPoint();
        int index = (pos.y() - row(0).y()) / m_view->rowHeight();
        if (pos.y() >= std::max(m_view->rulerHeight(), row(0).y()) && index < count()) {
            m_track = index;
            press(e);
            m_view->update();
            return true;
        }
        if (pos.y() >= m_view->rulerHeight()) {
            m_track = m_clip = -1;
            m_view->update();
        }
    }
    if (m_track < 0)
        return false;
    if (type == QEvent::ContextMenu) {
        auto pos = static_cast<QContextMenuEvent *>(event)->pos();
        if (!row(m_track).contains(pos))
            return false;
        menu(pos);
        return true;
    }
    if (type == QEvent::ShortcutOverride || type == QEvent::KeyPress) {
        auto *e = static_cast<QKeyEvent *>(event);
        if (!e->matches(QKeySequence::Copy) && !e->matches(QKeySequence::Paste)
            && e->key() != Qt::Key_Delete && e->key() != Qt::Key_Escape)
            return false;
        if (type == QEvent::KeyPress) {
            if (e->matches(QKeySequence::Copy))
                copy();
            else if (e->matches(QKeySequence::Paste))
                paste();
            else if (e->key() == Qt::Key_Delete)
                remove();
            else {
                m_drag = Drag::None;
                m_track = m_clip = -1;
                m_view->update();
            }
        }
        e->accept();
        return true;
    }
    return false;
}
} // namespace wp
