#include "agent/SoundOps.h"

#include "agent/Ids.h"
#include "app/sound/Mouth.h"
#include "core/Document.h"
#include "core/SoundCut.h"
#include "core/Storyboard.h"

#include <QFile>
#include <QFileInfo>
#include <QFuture>
#include <QtConcurrentRun>

#include <algorithm>
#include <cmath>
#include <functional>

namespace wp::agent {
namespace {

    Reply bad(const QString &why)
    {
        return { why, true };
    }

    // Frames are counted from 1, as everywhere for clients.
    int frameOf(qint64 sample, double fps)
    {
        return int(std::floor(double(sample) * fps / soundRate + 1e-6)) + 1;
    }

    struct Place {
        int track = -1, clip = -1;
        explicit operator bool() const { return track >= 0; }
    };

    // Clips are numbered through all tracks, as `wp_get sound` lists them.
    Place clipAt(const SoundTracks &tracks, int number)
    {
        for (int t = 0; t < tracks.size(); ++t) {
            if (number <= tracks[t].clips.size())
                return number >= 1 ? Place { t, number - 1 } : Place {};
            number -= int(tracks[t].clips.size());
        }
        return {};
    }

    int trackAt(const SoundTracks &tracks, const QString &name)
    {
        bool number = false;
        const int n = name.toInt(&number);
        if (number)
            return n >= 1 && n <= tracks.size() ? n - 1 : -1;
        for (int i = 0; i < tracks.size(); ++i)
            if (tracks[i].name.compare(name, Qt::CaseInsensitive) == 0)
                return i;
        return -1;
    }

    // Only what is not usual.
    QString clipRow(const SoundTracks &tracks, Place at, double fps)
    {
        int number = at.clip + 1;
        for (int i = 0; i < at.track; ++i)
            number += int(tracks[i].clips.size());
        const SoundClip &c = tracks[at.track].clips[at.clip];
        QString row = QStringLiteral("snd %1 F%2-%3").arg(number).arg(frameOf(c.start, fps)).arg(frameOf(c.end() - 1, fps));
        if (c.in)
            row += QStringLiteral(" from=%1").arg(frameOf(c.in, fps));
        if (c.gain != 1000)
            row += QStringLiteral(" gain=%1").arg(c.gain / 10);
        if (c.fadeIn || c.fadeOut)
            row += QStringLiteral(" fade=%1,%2").arg(frameOf(c.fadeIn, fps) - 1).arg(frameOf(c.fadeOut, fps) - 1);
        return row;
    }

    QString trackRow(const SoundTracks &tracks, int i)
    {
        const SoundTrack &t = tracks[i];
        QString row = QStringLiteral("trk %1 \"%2\"").arg(i + 1).arg(t.name);
        if (t.gain != 1000)
            row += QStringLiteral(" gain=%1").arg(t.gain / 10);
        if (t.mute)
            row += QStringLiteral(" mute");
        if (t.solo)
            row += QStringLiteral(" solo");
        return row;
    }

    Reply clip(Document &doc, QStringList words)
    {
        const QString usage = QStringLiteral(
            "snd N [at=F] [from=F] [len=F] [gain=80] [fade=4,12] [split=F] [del]. wp_get sound lists them");
        const double fps = doc.scene().fps;
        SoundTracks tracks = doc.scene().sound;
        const Place at = words.isEmpty() ? Place {} : clipAt(tracks, words.takeFirst().toInt());
        if (!at || words.isEmpty())
            return bad(usage);
        SoundTrack &track = tracks[at.track];
        SoundClip &c = track.clips[at.clip];
        bool gone = false, cutInTwo = false;
        for (const QString &word : std::as_const(words)) {
            const QString key = word.section(QLatin1Char('='), 0, 0), value = word.section(QLatin1Char('='), 1);
            bool ok = false;
            const int f = value.toInt(&ok);
            if (word == QLatin1String("del")) {
                track.clips.removeAt(at.clip);
                if (track.clips.isEmpty())
                    tracks.removeAt(at.track);
                gone = true;
                break;
            }
            if (key == QLatin1String("at") && ok && f >= 1 && f <= 1000000) {
                c.start = soundSample(f - 1, fps);
            } else if (key == QLatin1String("from") && ok && f >= 1 && f <= 1000000) {
                // What of the file is heard first; the end stays where it is in the file.
                const qint64 in = soundSample(f - 1, fps);
                if (in >= c.out)
                    return bad(QStringLiteral("from=%1 is behind its end").arg(f));
                c.in = in;
            } else if (key == QLatin1String("len") && ok && f >= 1) {
                c.out = std::min(c.source->samples, c.in + soundSample(f, fps));
            } else if (key == QLatin1String("gain") && ok && f >= 0 && f <= 400) {
                c.gain = f * 10;
            } else if (key == QLatin1String("fade")) {
                const int in = value.section(QLatin1Char(','), 0, 0).toInt(&ok);
                bool okOut = true;
                const int out = value.contains(QLatin1Char(',')) ? value.section(QLatin1Char(','), 1).toInt(&okOut) : 0;
                if (!ok || !okOut || in < 0 || out < 0)
                    return bad(usage);
                c.fadeIn = std::min(c.out - c.in, soundSample(in, fps));
                c.fadeOut = std::min(c.out - c.in, soundSample(out, fps));
                c.fadeInOffset = c.fadeOutOffset = 0;
            } else if (key == QLatin1String("split") && ok && f >= 2) {
                const qint64 cut = soundSample(f - 1, fps);
                if (cut <= c.start || cut >= c.end())
                    return bad(QStringLiteral("frame %1 is not inside it").arg(f));
                const SoundTracks one { { {}, { c } } };
                SoundClip tail = soundBetween(one, cut, c.end()).first().clips.first();
                tail.start += cut;
                c = soundBetween(one, 0, cut).first().clips.first();
                track.clips.insert(at.clip + 1, tail);
                cutInTwo = true;
                break; // `c` has moved
            } else {
                return bad(usage);
            }
        }
        doc.setSound(tracks, QObject::tr("Change Sound"));
        QString text = QStringLiteral("ok");
        if (!gone)
            text += QLatin1Char(' ') + clipRow(tracks, at, fps);
        if (cutInTwo)
            text += QStringLiteral(", ") + clipRow(tracks, { at.track, at.clip + 1 }, fps);
        return { text };
    }

    Reply track(Document &doc, const QString &rest)
    {
        const QString usage
            = QStringLiteral("trk N|NAME [gain=80] [mute|unmute] [solo|unsolo] [name=NEW] [del]");
        SoundTracks tracks = doc.scene().sound;
        const QStringList words = rest.split(QLatin1Char(' '), Qt::SkipEmptyParts);
        const int at = words.isEmpty() ? -1 : trackAt(tracks, words.first());
        if (at < 0 || words.size() < 2)
            return bad(usage);
        SoundTrack &t = tracks[at];
        bool gone = false;
        for (qsizetype i = 1; i < words.size(); ++i) {
            const QString &word = words[i];
            bool ok = false;
            const int gain = word.startsWith(QLatin1String("gain=")) ? word.mid(5).toInt(&ok) : 0;
            if (ok && gain >= 0 && gain <= 400)
                t.gain = gain * 10;
            else if (word == QLatin1String("mute") || word == QLatin1String("unmute"))
                t.mute = word == QLatin1String("mute");
            else if (word == QLatin1String("solo") || word == QLatin1String("unsolo"))
                t.solo = word == QLatin1String("solo");
            else if (word.startsWith(QLatin1String("name="))) {
                t.name = words.mid(i).join(QLatin1Char(' ')).mid(5).left(80);
                break;
            } else if (word == QLatin1String("del")) {
                tracks.removeAt(at);
                gone = true;
                break;
            } else
                return bad(usage);
        }
        doc.setSound(tracks, QObject::tr("Change Sound Track"));
        return { gone ? QStringLiteral("ok") : QStringLiteral("ok ") + trackRow(tracks, at) };
    }

    // "shot says 3 Wait here." or about the open one: "shot says Wait here."
    Reply shot(Document &doc, const QString &rest)
    {
        const QString usage = QStringLiteral(
            "shot split F | join [N] | len [N] F | does|says|note [N] TEXT. pg N opens one, wp_get shots lists them");
        const QStringList all = storyboard::shots(doc);
        const QString op = rest.section(QLatin1Char(' '), 0, 0);
        QString text = rest.section(QLatin1Char(' '), 1).trimmed();
        int number = doc.currentPage() + 1;
        const auto takeNumber = [&](bool also) {
            bool ok = false;
            const int n = text.section(QLatin1Char(' '), 0, 0).toInt(&ok);
            if (!ok || !also)
                return true;
            if (n < 1 || n > all.size())
                return false;
            number = n;
            text = text.section(QLatin1Char(' '), 1).trimmed();
            return true;
        };
        const auto missing = [&] { return bad(QStringLiteral("shots 1-%1").arg(all.size())); };
        const auto done = [&](int page) {
            const QStringList now = storyboard::shots(doc);
            const Scene *s = storyboard::shot(doc, now.value(page));
            return s ? Reply { QStringLiteral("ok shot %1/%2 \"%3\" %4f").arg(page + 1).arg(now.size()).arg(s->timelineName).arg(s->frameCount) }
                     : Reply { QStringLiteral("ok") };
        };
        if (doc.scene().kind != ProjectKind::Animation)
            return bad(QStringLiteral("shots are for animations"));
        if (op == QLatin1String("split")) {
            const int f = text.toInt();
            if (!storyboard::split(doc, f - 1))
                return bad(QStringLiteral("shot split F: a frame after the first, up to %1").arg(doc.scene().frameCount));
            return done(doc.currentPage());
        }
        if (op == QLatin1String("join")) {
            if (!takeNumber(true))
                return missing();
            QString why;
            if (!storyboard::join(doc, number - 1, &why))
                return bad(why);
            return done(number - 1);
        }
        if (op == QLatin1String("len")) {
            if (!takeNumber(text.contains(QLatin1Char(' '))))
                return missing();
            const int frames = text.toInt();
            if (frames < 1 || frames > 100000)
                return bad(usage);
            storyboard::setLength(doc, all.value(number - 1), frames);
            return done(number - 1);
        }
        const auto which = op == QLatin1String("does") ? std::optional(storyboard::Text::Action)
            : op == QLatin1String("says")              ? std::optional(storyboard::Text::Dialogue)
            : op == QLatin1String("note")              ? std::optional(storyboard::Text::Notes)
                                                       : std::nullopt;
        if (!which)
            return bad(usage);
        if (!takeNumber(text.contains(QLatin1Char(' '))))
            return missing();
        storyboard::setText(doc, all.value(number - 1), *which, text.replace(QLatin1String("\\n"), QLatin1String("\n")));
        return done(number - 1);
    }

    // Works on another thread; what it found is put into the project at the end.
    template <class Found> class SoundJob : public Job {
    public:
        SoundJob(std::function<Found()> find, std::function<Reply(const Found &)> put)
            : m_future(QtConcurrent::run(std::move(find)))
            , m_put(std::move(put))
        {
        }
        ~SoundJob() override { m_future.waitForFinished(); }
        bool step(int ms) override
        {
            if (ms < 0)
                m_future.waitForFinished();
            return !m_why.isEmpty() || m_future.isFinished();
        }
        QJsonObject result() override
        {
            if (!m_why.isEmpty())
                return textResult(m_why, true);
            const Reply r = m_put(m_future.result());
            return textResult(r.text, r.error);
        }
        void cancel(const QString &why) override { m_why = why; }

    private:
        QFuture<Found> m_future;
        std::function<Reply(const Found &)> m_put;
        QString m_why;
    };

    struct Read {
        std::shared_ptr<const SoundSource> source;
        QString error;
    };

} // namespace

bool isSoundOperation(const QString &verb)
{
    return verb == QLatin1String("snd") || verb == QLatin1String("trk") || verb == QLatin1String("shot");
}

bool isSoundJob(const QString &verb)
{
    return verb == QLatin1String("snd+") || verb == QLatin1String("mouths");
}

Reply soundOperation(const AppContext &ctx, const QString &line)
{
    Document &doc = *ctx.doc;
    const QString text = line.simplified();
    const QString op = text.section(QLatin1Char(' '), 0, 0), rest = text.section(QLatin1Char(' '), 1);
    if (op == QLatin1String("shot"))
        return shot(doc, rest);
    if (doc.scene().kind != ProjectKind::Animation)
        return bad(QStringLiteral("sound is for animations"));
    return op == QLatin1String("snd") ? clip(doc, rest.split(QLatin1Char(' '), Qt::SkipEmptyParts)) : track(doc, rest);
}

std::unique_ptr<Job> soundJob(const AppContext &ctx, const QString &line, const QString &file, QString *error)
{
    Document *doc = ctx.doc;
    const Scene &scene = doc->scene();
    const auto wrong = [error](const QString &why) {
        *error = why;
        return nullptr;
    };
    if (scene.kind != ProjectKind::Animation)
        return wrong(QStringLiteral("sound is for animations"));
    const QString text = line.simplified();
    const double fps = scene.fps;
    if (text.startsWith(QLatin1String("snd+"))) {
        int at = doc->currentFrame() + 1, gain = 100;
        QString into;
        if (const qsizetype t = text.indexOf(QLatin1String(" track=")); t >= 0)
            into = text.mid(t + 7).trimmed();
        for (const QString &word : text.section(QLatin1String(" track="), 0, 0).split(QLatin1Char(' '))) {
            bool ok = true;
            if (word.startsWith(QLatin1String("at=")))
                at = word.mid(3).toInt(&ok);
            else if (word.startsWith(QLatin1String("gain=")))
                gain = word.mid(5).toInt(&ok);
            if (!ok || at < 1 || at > 1000000 || gain < 0 || gain > 400)
                return wrong(QStringLiteral("snd+ NAME.wav [at=F] [gain=0..400] [track=NAME]"));
        }
        if (file.isEmpty())
            return wrong(QStringLiteral("no sound of this name in the MCP folder. files lists it"));
        return std::make_unique<SoundJob<Read>>(
            [file] {
                Read out;
                QFile f(file);
                if (!f.open(QIODevice::ReadOnly) || f.size() > qint64(UINT32_MAX))
                    out.error = QStringLiteral("the file cannot be read");
                else
                    out.source = SoundSource::decode(f.readAll(), &out.error);
                return out;
            },
            [doc, file, at, gain, into, fps](const Read &read) {
                if (!read.source)
                    return bad(QStringLiteral("the sound cannot be read: %1").arg(read.error));
                SoundTracks tracks = doc->scene().sound;
                SoundClip c { read.source, soundSample(at - 1, fps), 0, read.source->samples };
                c.gain = gain * 10;
                // One file is kept once, however often it is used.
                for (const SoundTrack &t : std::as_const(tracks))
                    for (const SoundClip &other : t.clips)
                        if (other.source->id == c.source->id)
                            c.source = other.source;
                int row = into.isEmpty() ? -1 : trackAt(tracks, into);
                if (row >= 0) {
                    tracks[row].clips << c;
                } else {
                    row = int(tracks.size());
                    tracks << SoundTrack { into.isEmpty() ? QFileInfo(file).completeBaseName() : into, { c } };
                }
                doc->setSound(tracks, QObject::tr("Add Sound Track"));
                return Reply { QStringLiteral("ok ") + clipRow(tracks, { row, int(tracks[row].clips.size()) - 1 }, fps)
                    + QStringLiteral(" on ") + trackRow(tracks, row) };
            });
    }
    // mouths TRACK on=LAYER to=A,B,C,D,E,F
    const QString usage = QStringLiteral("mouths TRACK on=LAYER to=CLOSED,SMALL,OPEN,WIDE,ROUND,TEETH (names of drawings)");
    const qsizetype on = text.indexOf(QLatin1String(" on=")), to = text.indexOf(QLatin1String(" to="));
    if (on < 0 || to < on)
        return wrong(usage);
    const int row = trackAt(scene.sound, text.mid(7, on - 7).trimmed());
    const Uid layer = ids::find(*doc, text.mid(on + 4, to - on - 4).trimmed());
    QStringList drawings = text.mid(to + 4).split(QLatin1Char(','));
    for (QString &d : drawings)
        d = d.trimmed();
    if (row < 0)
        return wrong(QStringLiteral("no such sound track. wp_get sound lists them"));
    const Layer *l = doc->layer(layer);
    if (!l || !l->isDrawingLayer() || drawings.size() != 6)
        return wrong(usage);
    for (const QString &d : std::as_const(drawings))
        if (!l->drawings.contains(d))
            return wrong(QStringLiteral("layer %1 has no drawing \"%2\"").arg(ids::layer(*doc, layer), d.left(30)));
    return std::make_unique<SoundJob<MouthPlan>>(
        [track = scene.sound[row], fps, frames = scene.frameCount] { return analyseMouth(track, fps, frames); },
        [doc, layer, drawings, name = scene.sound[row].name](const MouthPlan &plan) {
            if (!applyMouth(*doc, layer, plan, drawings, name))
                return bad(QStringLiteral("nothing is said there, or the layer is locked"));
            return Reply { QStringLiteral("ok mouths F%1-%2 on %3").arg(plan.first + 1).arg(plan.first + plan.shapes.size()).arg(ids::layer(*doc, layer)) };
        });
}

Reply listSound(Document &doc)
{
    const SoundTracks &tracks = doc.scene().sound;
    const double fps = doc.scene().fps;
    if (tracks.isEmpty())
        return { QStringLiteral("no sound") };
    QStringList rows;
    for (int i = 0; i < tracks.size(); ++i) {
        rows << trackRow(tracks, i);
        for (int k = 0; k < tracks[i].clips.size(); ++k)
            rows << QLatin1Char(' ') + clipRow(tracks, { i, k }, fps);
    }
    return { rows.join(QLatin1Char('\n')) };
}

Reply listShots(Document &doc, int offset)
{
    const QStringList all = storyboard::shots(doc);
    if (offset < 0 || offset > all.size())
        return bad(QStringLiteral("offset 0..%1").arg(all.size()));
    QStringList rows;
    for (int i = offset; i < all.size() && i < offset + 40; ++i) {
        const Scene *s = storyboard::shot(doc, all[i]);
        if (!s)
            continue;
        QString row = QStringLiteral("%1%2 \"%3\" %4f").arg(i + 1).arg(i == doc.currentPage() ? QStringLiteral("*") : QString(), all[i]).arg(s->frameCount);
        const auto add = [&row](const char *key, const QString &text) {
            if (!text.isEmpty())
                row += QStringLiteral(" %1: %2").arg(QLatin1String(key), text.simplified().left(200));
        };
        add("does", s->shotAction);
        add("says", s->shotDialogue);
        add("note", s->pageNotes);
        rows << row;
    }
    if (offset + 40 < all.size())
        rows << QStringLiteral("more @%1").arg(offset + 40);
    return { rows.join(QLatin1Char('\n')) };
}

} // namespace wp::agent
