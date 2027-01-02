#include "render/Space3D.h"

#include <QCache>
#include <QHash>
#include <QCoreApplication>
#include <QMutex>
#include <QThread>

#include <algorithm>
#include <cmath>

namespace wp {

namespace {

    // The longest side a layer is rendered at.
    constexpr int kMostPixels = 4096;

    struct Cache {
        QMutex mutex;
        QCache<QByteArray, QImage> images { 128 * 1024 }; // Cost in kilobytes
    };

    Cache &cache()
    {
        static Cache c;
        return c;
    }

    QByteArray keyOf(quint64 revision, const WpSpaceView &v, const QString &values)
    {
        QByteArray key;
        const auto add = [&](const auto &x) {
            key.append(reinterpret_cast<const char *>(&x), qsizetype(sizeof x));
        };
        add(revision);
        add(v.width);
        add(v.height);
        add(v.flags);
        add(v.own_camera);
        if (v.own_camera) {
            add(v.eye);
            add(v.target);
            add(v.lens);
            add(v.ortho);
            add(v.shift_x);
            add(v.shift_y);
            add(v.roll);
        }
        add(v.line_scale);
        return key + values.toUtf8();
    }

    struct StandIn {
        QString values;
        QImage image;
        bool draft = false;
    };

    QHash<quint64, StandIn> &standIns()
    {
        static QHash<quint64, StandIn> s;
        return s;
    }

    bool onInterfaceThread()
    {
        const auto *app = QCoreApplication::instance();
        return app && QThread::currentThread() == app->thread();
    }

} // namespace

void setSpace3DStandIn(quint64 revision, const QString &values, const QImage &image, bool draft)
{
    // No more than the scene before and after a gesture are ever needed.
    if (standIns().size() >= 4)
        standIns().clear();
    standIns().insert(revision, { values, image, draft });
}

void clearSpace3DStandIn(quint64 revision)
{
    if (revision)
        standIns().remove(revision);
    else
        standIns().clear();
}

WpSpaceView space3dView(const QSize &size)
{
    WpSpaceView v {};
    v.width = size.width();
    v.height = size.height();
    v.line_scale = 1.0;
    return v;
}

QImage renderSpace3D(
    const Scene3D &space, const WpSpaceView &view, const QString &values, QString *error)
{
    const QByteArray key = keyOf(space.revision(), view, values);
    {
        const QMutexLocker lock(&cache().mutex);
        if (const QImage *known = cache().images.object(key))
            return *known;
    }
    if (view.width <= 0 || view.height <= 0)
        return {};
    QImage image(view.width, view.height, QImage::Format_ARGB32_Premultiplied);
    if (image.isNull())
        return {};
    WpSpaceImages out {};
    out.color = reinterpret_cast<uint32_t *>(image.bits());
    WpError why {};
    if (!wp_space_render(space.handle(), &view, values.toUtf8().constData(), &out, &why)) {
        if (error)
            *error = QString::fromUtf8(why.text);
        return {};
    }
    const QMutexLocker lock(&cache().mutex);
    cache().images.insert(key, new QImage(image), int(image.sizeInBytes() / 1024 + 1));
    return image;
}

std::shared_ptr<const Space3DPasses> space3dPasses(
    const GeneratorSettings &settings, int frame, const QSize &size, double lineScale)
{
    if (!settings.space || size.isEmpty())
        return {};
    WpSpaceView view = space3dView(size);
    view.line_scale = lineScale;
    const QString values = space3dValues(settings, frame);
    const QByteArray key = keyOf(settings.space->revision(), view, values);
    static QMutex mutex;
    static QVector<QPair<QByteArray, std::shared_ptr<const Space3DPasses>>> kept;
    {
        const QMutexLocker lock(&mutex);
        for (const auto &k : std::as_const(kept))
            if (k.first == key)
                return k.second;
    }
    auto out = std::make_shared<Space3DPasses>();
    WpSpaceImages images {};
    const auto buffer = [&](QImage &image) {
        image = QImage(size, QImage::Format_ARGB32_Premultiplied);
        return image.isNull() ? nullptr : reinterpret_cast<uint32_t *>(image.bits());
    };
    images.color = buffer(out->colour);
    images.flat = buffer(out->flat);
    images.shade = buffer(out->shade);
    images.lines = buffer(out->lines);
    out->depth.resize(qsizetype(size.width()) * size.height());
    out->ids.resize(out->depth.size());
    images.depth = out->depth.data();
    images.ids = out->ids.data();
    WpError why {};
    if (!images.color || !images.flat || !images.shade || !images.lines
        || !wp_space_render(settings.space->handle(), &view, values.toUtf8().constData(), &images, &why))
        return {};
    const QMutexLocker lock(&mutex);
    kept.prepend({ key, out });
    kept.resize(std::min<qsizetype>(kept.size(), 2));
    return out;
}

QString space3dValues(const GeneratorSettings &settings, double frame)
{
    QString out;
    if (settings.space && settings.space->runs())
        out = QStringLiteral("frame %1\n").arg(frame, 0, 'g', 12);
    for (auto it = settings.tracks.cbegin(); it != settings.tracks.cend(); ++it)
        out += it.key() + QLatin1Char(' ') + QString::number(it->valueAt(frame), 'g', 12)
            + QLatin1Char('\n');
    return out;
}

void drawSpace3D(QPainter &p, const GeneratorSettings &settings, int frame, const QSize &camera)
{
    if (!settings.space || camera.isEmpty())
        return;
    // At the resolution the picture is shown at.
    const double shown = std::sqrt(std::abs(p.deviceTransform().determinant()));
    const double most = double(kMostPixels) / std::max(camera.width(), camera.height());
    const double scale = std::clamp(std::isfinite(shown) ? shown : 1.0, 1.0 / 64, most);
    const QSize size(std::max(1, qRound(camera.width() * scale)),
        std::max(1, qRound(camera.height() * scale)));
    WpSpaceView view = space3dView(size);
    view.line_scale = scale;
    const QString values = space3dValues(settings, frame);
    QImage image;
    if (onInterfaceThread()) {
        const auto it = standIns().constFind(settings.space->revision());
        if (it != standIns().cend() && it->values == values
            && (it->draft || it->image.width() >= size.width() * 0.98))
            image = it->image;
    }
    if (image.isNull())
        image = renderSpace3D(*settings.space, view, values);
    if (image.isNull())
        return;
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);
    p.drawImage(
        QRectF(-camera.width() / 2.0, -camera.height() / 2.0, camera.width(), camera.height()),
        image);
}

} // namespace wp
