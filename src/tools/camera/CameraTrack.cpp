#include "tools/camera/CameraTrack.h"

#include "render/Renderer.h"

#include <widerpro_rs.h>

#include <QImage>
#include <QPainter>

#include <algorithm>
#include <cmath>
#include <vector>

namespace wp {

namespace {
    constexpr double kBoxPixels = 44; // The longer side of the box, as compared
    constexpr float kLost = 0.38f;

    struct Grey {
        int w = 0, h = 0;
        std::vector<uint8_t> pixels;
        int look = 0; // Which appearance: 0 is the one the user boxed
    };

    // Another drawing of the same thing is first found a little off. Where it
    // lies between two frames that showed the boxed one, how far off is known.
    void settle(QMap<int, QPointF> &points, const QMap<int, int> &seenAs)
    {
        QMap<int, std::pair<QPointF, int>> off; // By look: sum and number
        int before = -1;
        for (auto it = seenAs.cbegin(); it != seenAs.cend(); ++it) {
            if (it.value() != 0)
                continue;
            if (before >= 0)
                for (int f = before + 1; f < it.key(); ++f) {
                    const double t = double(f - before) / (it.key() - before);
                    const QPointF expected
                        = points.value(before) * (1 - t) + points.value(it.key()) * t;
                    auto &sum = off[seenAs.value(f)];
                    sum.first += points.value(f) - expected;
                    ++sum.second;
                }
            before = it.key();
        }
        for (auto it = seenAs.cbegin(); it != seenAs.cend(); ++it)
            if (const auto found = off.constFind(it.value()); found != off.cend())
                points[it.key()] -= found->first / found->second;
    }

    // The part `area` of the stage as it looks on paper, `scale` pixels a unit.
    Grey look(const Scene &scene, const Layer *layer, int frame, const QRectF &area, double scale)
    {
        Grey g;
        g.w = std::clamp(int(std::lround(area.width() * scale)), 2, 1024);
        g.h = std::clamp(int(std::lround(area.height() * scale)), 2, 1024);
        QImage image(g.w, g.h, QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::white);
        QPainter p(&image);
        p.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
        p.scale(scale, scale);
        p.translate(-area.topLeft());
        Renderer::Options options;
        options.drawBackground = false;
        options.output = true;
        Renderer::drawLayer(p, scene, layer ? *layer : *scene.root, frame, options);
        p.end();
        g.pixels.resize(size_t(g.w) * size_t(g.h));
        for (int y = 0; y < g.h; ++y) {
            const auto *row = reinterpret_cast<const QRgb *>(image.constScanLine(y));
            for (int x = 0; x < g.w; ++x)
                g.pixels[size_t(y) * g.w + x] = uint8_t(qGray(row[x]));
        }
        return g;
    }
}

TrackResult trackDrawing(const Scene &scene, Uid layerId, const QRectF &box, int from, int to,
    const std::function<bool(int)> &progress)
{
    TrackResult result;
    if (box.width() < 2 || box.height() < 2 || from < 0 || from >= scene.frameCount)
        return result;
    // Seen without the camera: the places are those of the drawing itself.
    const auto still = scene.snapshot();
    still->camera = {};
    still->cameraShake = {};
    still->rig.follow = {};
    still->rig.others.clear();
    still->rig.cuts.clear();
    const Layer *layer = layerId ? still->findLayer(layerId) : nullptr;

    const double scale = std::min(1.0, kBoxPixels / std::max(box.width(), box.height()));
    QVector<Grey> looks { look(*still, layer, from, box, scale) };
    QPointF at = box.center(), speed;
    result.points.insert(from, at);
    QMap<int, int> seenAs { { from, 0 } };
    int learnt = 0;
    const double radius = std::max(box.width(), box.height()) * 1.3;
    for (int frame = from + 1; frame <= std::min(to, still->frameCount - 1); ++frame) {
        if (progress && !progress(frame))
            break;
        const QPointF expected = at + speed;
        const QRectF window(expected - QPointF(box.width() / 2 + radius, box.height() / 2 + radius),
            QSizeF(box.width() + 2 * radius, box.height() + 2 * radius));
        const Grey area = look(*still, layer, frame, window, scale);
        float best = -2;
        QPointF found;
        int as = 0;
        // The newest look first; the one the user boxed always takes part.
        for (const Grey &what : std::as_const(looks)) {
            float out[3];
            if (!wp_track_find(area.pixels.data(), area.w, area.h, what.pixels.data(), what.w,
                    what.h, float((area.w - what.w) / 2.0), float((area.h - what.h) / 2.0), 0.25f,
                    out))
                continue;
            if (out[2] > best) {
                best = out[2];
                as = what.look;
                found = window.topLeft()
                    + QPointF(out[0] + what.w / 2.0, out[1] + what.h / 2.0) / scale;
            }
        }
        if (best < kLost) {
            result.lostAt = frame;
            break;
        }
        speed = found - at;
        at = found;
        result.points.insert(frame, at);
        seenAs.insert(frame, best < 0.8f ? learnt + 1 : as);
        // A drawing that looks different (the wings up, then down) is
        // remembered, so that it is known when it comes again.
        if (best < 0.8f) {
            if (looks.size() >= 5)
                looks.removeAt(1);
            Grey next = look(*still, layer, frame,
                QRectF(at - QPointF(box.width(), box.height()) / 2, box.size()), scale);
            next.look = ++learnt;
            looks.push_back(std::move(next));
        }
    }
    settle(result.points, seenAs);
    return result;
}

} // namespace wp
