#include "io/SoundIO.h"

#include <QCoreApplication>
#include <QJsonArray>

namespace wp::io::detail {

QJsonObject soundToJson(const SoundTracks &tracks, Sources *files)
{
    QJsonObject embedded;
    QJsonArray rows;
    for (const auto &track : tracks) {
        QJsonArray clips;
        for (const auto &c : track.clips) {
            const auto &id = c.source->id;
            if (files)
                files->insert(id, c.source);
            else if (!embedded.contains(id))
                embedded[id] = QString::fromLatin1(c.source->bytes.toBase64());
            QJsonArray keys;
            for (const auto &k : c.keys)
                keys.append(QJsonArray { k.at, k.gain });
            clips.append(QJsonObject { { "source", id }, { "start", c.start }, { "in", c.in },
                { "out", c.out }, { "fadeIn", c.fadeIn }, { "fadeOut", c.fadeOut },
                { "fadeInOffset", c.fadeInOffset }, { "fadeOutOffset", c.fadeOutOffset },
                { "gain", c.gain }, { "keys", keys } });
        }
        rows.append(QJsonObject { { "name", track.name }, { "gain", track.gain },
            { "mute", track.mute }, { "solo", track.solo }, { "clips", clips } });
    }
    QJsonObject obj { { "tracks", rows } };
    if (!files)
        obj["files"] = embedded;
    return obj;
}

bool readSound(const QJsonObject &obj, SoundTracks &tracks, const Sources *files, QString *error)
{
    const auto fail = [&]() {
        if (error)
            *error = QCoreApplication::translate("wp::io", "The sound track is damaged.");
        return false;
    };
    Sources local;
    if (!files) {
        const auto data = obj.value("files").toObject();
        for (auto it = data.begin(); it != data.end(); ++it) {
            auto file = SoundSource::decode(
                QByteArray::fromBase64(it.value().toString().toLatin1()), error);
            if (!file || file->id != it.key())
                return fail();
            local.insert(it.key(), file);
        }
        files = &local;
    }
    if (!obj.value("tracks").isArray())
        return fail();
    const auto valid = [](int gain) { return gain >= 0 && gain <= 8000; };
    for (const auto &v : obj.value("tracks").toArray()) {
        const auto row = v.toObject();
        SoundTrack t;
        t.name = row.value("name").toString();
        t.mute = row.value("mute").toBool();
        t.solo = row.value("solo").toBool();
        t.gain = row.value("gain").toInt(1000);
        if (!valid(t.gain) || !row.value("clips").isArray())
            return fail();
        for (const auto &item : row.value("clips").toArray()) {
            const auto clip = item.toObject();
            SoundClip c;
            c.source = files->value(clip.value("source").toString());
            c.start = clip.value("start").toInteger(-1);
            c.in = clip.value("in").toInteger(-1);
            c.out = clip.value("out").toInteger(-1);
            c.fadeIn = clip.value("fadeIn").toInteger();
            c.fadeOut = clip.value("fadeOut").toInteger();
            c.fadeInOffset = clip.value("fadeInOffset").toInteger();
            c.fadeOutOffset = clip.value("fadeOutOffset").toInteger();
            c.gain = clip.value("gain").toInt(1000);
            if (!c.source || c.start < 0 || c.start > 1000000000000LL || c.in < 0 || c.out <= c.in
                || c.out > c.source->samples || !valid(c.gain) || c.fadeIn < 0 || c.fadeOut < 0
                || c.fadeInOffset < 0 || c.fadeInOffset > c.fadeIn || c.fadeOutOffset < 0
                || c.fadeOutOffset > c.fadeOut || c.fadeIn > c.source->samples
                || c.fadeOut > c.source->samples)
                return fail();
            for (const auto &point : clip.value("keys").toArray()) {
                const auto a = point.toArray();
                SoundKey k { a.at(0).toInteger(-1), a.at(1).toInt(-1) };
                if (k.at < 0 || k.at > c.source->samples || !valid(k.gain)
                    || (!c.keys.isEmpty() && c.keys.last().at >= k.at))
                    return fail();
                c.keys.append(k);
            }
            t.clips.append(c);
        }
        tracks.append(t);
    }
    return true;
}
} // namespace wp::io::detail
