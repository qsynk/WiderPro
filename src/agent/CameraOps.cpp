#include "agent/CameraOps.h"

#include "agent/Ids.h"
#include "core/Document.h"
#include "core/Scene.h"

#include <QHash>

#include <algorithm>
#include <cmath>

namespace wp::agent {

namespace {

    const QString kUsage = QStringLiteral(
        "cam look X Y ZOOM | cam follow ID|off [close=0..100 dead=0..80 ahead=N border=bg|off|X,Y,W,H "
        "from=N to=N] | cam preset NAME from=N to=N [ease=soft|even|in|out on=ID]");

    Reply bad(const QString &why)
    {
        return { why, true };
    }

    // Places are given like everywhere in scripts: 0..1000 both ways over the
    // picture as the camera first sees it.
    QPointF onStage(const Scene &s, double x, double y)
    {
        return { (x / 1000.0 - 0.5) * s.width, (y / 1000.0 - 0.5) * s.height };
    }

    bool number(const QString &text, double lo, double hi, double *out)
    {
        bool ok = false;
        const double v = text.toDouble(&ok);
        if (!ok || !std::isfinite(v) || v < lo || v > hi)
            return false;
        *out = v;
        return true;
    }

    int zoomAt(const Scene &s, int frame)
    {
        const QTransform m = s.cameraMatrixAt(frame);
        const double scale = QLineF(m.map(QPointF()), m.map(QPointF(1, 0))).length();
        return int(std::lround(100.0 / std::max(1e-6, scale)));
    }

    QString place(const Scene &s, int frame)
    {
        const QPointF c = s.cameraMatrixAt(frame).map(QPointF());
        return QStringLiteral("%1 %2 %3%")
            .arg(std::lround((c.x() / s.width + 0.5) * 1000))
            .arg(std::lround((c.y() / s.height + 0.5) * 1000))
            .arg(zoomAt(s, frame));
    }

} // namespace

bool isCameraOperation(const QString &line)
{
    const QStringList a = line.simplified().split(QLatin1Char(' '));
    return a.value(0) == QLatin1String("cam")
        && (a.value(1) == QLatin1String("look") || a.value(1) == QLatin1String("follow")
            || a.value(1) == QLatin1String("preset"));
}

Reply cameraOperation(const AppContext &ctx, const QString &line, int frame)
{
    Document &doc = *ctx.doc;
    const Scene &s = doc.scene();
    QStringList a = line.simplified().split(QLatin1Char(' '));
    const QString what = a.value(1);
    a.remove(0, 2);
    QStringList plain;
    QHash<QString, QString> named;
    for (const QString &word : std::as_const(a)) {
        const qsizetype at = word.indexOf(QLatin1Char('='));
        if (at < 0)
            plain << word;
        else
            named.insert(word.left(at), word.mid(at + 1));
    }
    const auto allowed = [&](const QStringList &keys) {
        return std::all_of(named.keyBegin(), named.keyEnd(),
            [&](const QString &k) { return keys.contains(k); });
    };
    // Frames are counted from 1.
    const auto frameOf = [&](const char *key, int fallback, int *out) {
        *out = fallback;
        if (!named.contains(QLatin1String(key)))
            return true;
        double v;
        if (!number(named.value(QLatin1String(key)), 1, s.frameCount, &v))
            return false;
        *out = int(v) - 1;
        return true;
    };
    const QString badFrame = QStringLiteral("frames are 1..%1").arg(s.frameCount);
    const QString label = QObject::tr("MCP edit");
    const int camera = s.rig.cameraAt(frame);

    if (what == QLatin1String("look")) {
        double x, y, zoom;
        if (plain.size() != 3 || !named.isEmpty() || !number(plain[0], -10000, 11000, &x)
            || !number(plain[1], -10000, 11000, &y) || !number(plain[2], 2, 5000, &zoom))
            return bad(QStringLiteral("cam look X Y ZOOM (0..1000 places, zoom percent 2..5000)"));
        const QPointF at = onStage(s, x, y);
        doc.modifyCameraState(label, [&](CameraState &state) {
            LayerTransform &t = state.transform(camera);
            t.channel(Channel::PosX).setKey(frame, at.x());
            t.channel(Channel::PosY).setKey(frame, at.y());
            t.channel(Channel::ScaleX).setKey(frame, 100.0 / zoom);
            t.channel(Channel::ScaleY).setKey(frame, 100.0 / zoom);
        });
        const bool followed
            = camera::followWeight(s.rig.followOf(camera), s.frameCount, frame) > 0;
        return { QStringLiteral("ok cam f%1 %2%3")
                     .arg(frame + 1)
                     .arg(place(s, frame),
                         followed ? QStringLiteral(" (following: only zoom counts; cam follow off)")
                                  : QString()) };
    }

    if (what == QLatin1String("follow")) {
        if (plain.size() != 1
            || !allowed({ "close", "dead", "ahead", "border", "from", "to" }))
            return bad(kUsage);
        if (plain[0] == QLatin1String("off")) {
            if (!named.isEmpty())
                return bad(kUsage);
            doc.modifyCameraState(
                label, [&](CameraState &state) { state.rig.followOf(camera) = CameraFollow(); });
            return { QStringLiteral("ok cam follow off") };
        }
        const Uid uid = ids::find(doc, plain[0]);
        const Layer *layer = doc.layer(uid);
        if (!layer || layer == doc.rootLayer())
            return bad(QStringLiteral("no layer %1: wp_get layers").arg(plain[0].left(24)));
        CameraFollow f = s.rig.followOf(camera);
        if (f.layer != uid || f.target != CameraFollow::Target::Layer) {
            f = CameraFollow();
            f.target = CameraFollow::Target::Layer;
            f.layer = uid;
        }
        f.enabled = true;
        double v;
        if (named.contains("close")) {
            if (!number(named["close"], 0, 100, &v))
                return bad(QStringLiteral("close=0..100"));
            f.closeness = v;
        }
        if (named.contains("dead")) {
            if (!number(named["dead"], 0, 80, &v))
                return bad(QStringLiteral("dead=0..80 (percent of the frame)"));
            f.deadZone = v;
        }
        if (named.contains("ahead")) {
            if (!number(named["ahead"], 0, 240, &v))
                return bad(QStringLiteral("ahead=0..240 frames"));
            f.lookAhead = int(v);
        }
        int from, to;
        if (!frameOf("from", f.from, &from) || !frameOf("to", f.to, &to)
            || (to >= 0 && to < from))
            return bad(badFrame);
        f.from = from;
        f.to = to;
        if (const QString border = named.value("border"); border == QLatin1String("off")) {
            f.border = {};
            f.borderDepth = 0;
        } else if (border == QLatin1String("bg")) {
            const Layer *bg = camera::background(s, 0);
            if (!bg)
                return bad(QStringLiteral("no layer is as large as the frame on frame 1"));
            f.border = camera::layerBounds(*bg, 0);
            f.borderDepth = camera::depthOf(*bg, 0);
        } else if (named.contains("border")) {
            const QStringList n = border.split(QLatin1Char(','));
            double x, y, w, h;
            if (n.size() != 4 || !number(n[0], -10000, 11000, &x) || !number(n[1], -10000, 11000, &y)
                || !number(n[2], 1, 21000, &w) || !number(n[3], 1, 21000, &h))
                return bad(QStringLiteral("border=bg|off|X,Y,W,H"));
            f.border = QRectF(onStage(s, x, y), QSizeF(w / 1000 * s.width, h / 1000 * s.height));
            f.borderDepth = 0;
        }
        doc.modifyCameraState(
            label, [&](CameraState &state) { state.rig.followOf(camera) = f; });
        return { QStringLiteral("ok cam follow %1 f%2 %3")
                     .arg(ids::layer(doc, uid))
                     .arg(frame + 1)
                     .arg(place(s, frame)) };
    }

    // preset
    const auto move = camera::moveFromId(plain.value(0));
    if (plain.size() != 1 || !move || !allowed({ "from", "to", "ease", "on" })) {
        QStringList names;
        for (int i = 0; i <= int(CameraMove::Handheld); ++i)
            names << camera::moveId(CameraMove(i));
        return bad(QStringLiteral("cam preset %1 from= to=").arg(names.join(QLatin1Char('|'))));
    }
    int from, to;
    if (!frameOf("from", frame, &from) || !frameOf("to", s.frameCount - 1, &to) || to <= from)
        return bad(badFrame + QStringLiteral(", to after from"));
    const int ease = QStringList { "soft", "even", "in", "out" }.indexOf(named.value("ease", "soft"));
    if (ease < 0)
        return bad(QStringLiteral("ease=soft|even|in|out"));
    QRectF focus;
    if (*move == CameraMove::FocusTo) {
        const Layer *layer = named.contains("on") ? doc.layer(ids::find(doc, named["on"]))
                                                  : doc.currentLayer();
        if (layer)
            focus = camera::layerBounds(*layer, to);
        if (focus.isEmpty())
            return bad(QStringLiteral("focus needs on=ID, a layer with a drawing at the end"));
    }
    const int cam = s.rig.cameraAt(from);
    doc.modifyCameraState(label, [&](CameraState &state) {
        camera::applyMove(state, cam, *move, from, to, CameraEase(ease),
            QSizeF(s.width, s.height), focus);
    });
    return { QStringLiteral("ok cam %1 f%2 %3 -> f%4 %5")
                 .arg(plain[0])
                 .arg(from + 1)
                 .arg(place(s, from))
                 .arg(to + 1)
                 .arg(place(s, to)) };
}

Reply describeCamera(Document &doc)
{
    const Scene &s = doc.scene();
    QStringList rows;
    rows << QStringLiteral("f%1 %2 %3 (x y 0..1000 zoom)")
                .arg(doc.currentFrame() + 1)
                .arg(QChar(u'A' + s.rig.cameraAt(doc.currentFrame())))
                .arg(place(s, doc.currentFrame()));
    for (int n = 0; n < s.rig.cameraCount(); ++n) {
        const LayerTransform &t = n ? s.rig.others[n - 1].move : s.camera;
        QStringList keys;
        for (const int f : t.keyFrames()) {
            if (keys.size() == 24) {
                keys << QStringLiteral("... %1 keys").arg(t.keyFrames().size());
                break;
            }
            keys << QString::number(f + 1);
        }
        QString row = QString(QChar(u'A' + n)) + QStringLiteral(" keys ")
            + (keys.isEmpty() ? QStringLiteral("none") : keys.join(QLatin1Char(',')));
        const CameraFollow &f = s.rig.followOf(n);
        if (f.target != CameraFollow::Target::None) {
            row += QStringLiteral("; follow ")
                + (f.target == CameraFollow::Target::Layer
                        ? ids::layer(doc, f.layer)
                        : QStringLiteral("%1 points").arg(f.points.size()))
                + QStringLiteral(" close=%1 dead=%2 from=%3 to=%4")
                      .arg(std::lround(f.closeness))
                      .arg(std::lround(f.deadZone))
                      .arg(f.from + 1)
                      .arg(f.to < 0 ? s.frameCount : f.to + 1);
            if (!f.border.isEmpty())
                row += QStringLiteral(" border");
            if (!f.enabled)
                row += QStringLiteral(" off");
        }
        rows << row;
    }
    if (!s.rig.cuts.isEmpty()) {
        QStringList cuts;
        for (auto it = s.rig.cuts.cbegin(); it != s.rig.cuts.cend(); ++it)
            cuts << QStringLiteral("%1:%2").arg(it.key() + 1).arg(QChar(u'A' + it.value()));
        rows << QStringLiteral("switches ") + cuts.join(QLatin1Char(' '));
    }
    if (s.cameraShake.enabled)
        rows << QStringLiteral("shake f%1-%2 %3px")
                    .arg(s.cameraShake.startFrame + 1)
                    .arg(s.cameraShake.endFrame < 0 ? s.frameCount : s.cameraShake.endFrame + 1)
                    .arg(std::lround(s.cameraShake.amplitude));
    return { rows.join(QLatin1Char('\n')) };
}

} // namespace wp::agent
