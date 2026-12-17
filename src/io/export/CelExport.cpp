#include "io/export/CelExport.h"

#include "io/export/AtomicFile.h"
#include "io/export/TgaWriter.h"
#include "io/export/TiffWriter.h"
#include "io/xdts/Xdts.h"
#include "render/Renderer.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QPainter>
#include <QSet>

#include <algorithm>
#include <cmath>

namespace wp::io {

namespace {

QString tr(const char *s)
{
    return QCoreApplication::translate("wp::io::CelExport", s);
}

QString sanitize(const QString &name)
{
    QString out;
    for (const QChar c : name.trimmed()) {
        if (c.isLetterOrNumber() || c == QLatin1Char('_') || c == QLatin1Char('-'))
            out += c;
        else if (c == QLatin1Char('.') || c == QLatin1Char(' '))
            out += QLatin1Char('_');
        else if (c.unicode() < 128)
            out += QLatin1Char('_');
        else
            out += c;
    }
    return out.isEmpty() ? QStringLiteral("layer") : out;
}

QString csvField(const QString &s)
{
    if (!s.contains(QLatin1Char(',')) && !s.contains(QLatin1Char('"')) && !s.contains(QLatin1Char('\n')))
        return s;
    QString e = s;
    e.replace(QLatin1Char('"'), QStringLiteral("\"\""));
    return QLatin1Char('"') + e + QLatin1Char('"');
}

bool writeText(const QString &path, const QByteArray &data)
{
    return writeFileAtomic(path, [&](const QString &tmp) {
        QFile f(tmp);
        return f.open(QIODevice::WriteOnly) && f.write(data) == data.size();
    });
}

} // namespace

QString celFormatExtension(CelFileFormat f)
{
    switch (f) {
    case CelFileFormat::Png:
        return QStringLiteral("png");
    case CelFileFormat::Tga:
        return QStringLiteral("tga");
    case CelFileFormat::Tiff:
        return QStringLiteral("tif");
    }
    return QStringLiteral("png");
}

QString celBaseName(const QString &layerName, const QString &drawing, int digits)
{
    const QString layer = sanitize(layerName);
    int n = 0;
    while (n < drawing.size() && drawing[n].isDigit())
        ++n;
    digits = std::clamp(digits, 1, 9);
    if (n == 0)
        return layer + QLatin1Char('_') + sanitize(drawing);
    const QString num = drawing.left(std::min(n, 9)).rightJustified(digits, QLatin1Char('0'));
    const QString rest = drawing.mid(n);
    return layer + num + (rest.isEmpty() ? QString() : sanitize(rest));
}

QVector<CelPlan> planCels(const Scene &scene, const CelExportOptions &o)
{
    QVector<CelPlan> plan;
    const int last = std::clamp(o.to < 0 ? scene.frameCount - 1 : o.to, 0, scene.frameCount - 1);
    const int first = std::clamp(o.from, 0, last);

    QVector<Layer *> layers;
    if (o.layers.isEmpty()) {
        for (Layer *l : scene.drawingLayers())
            if (l->isEffectivelyVisible() && !l->draft)
                layers.push_back(l);
    } else {
        for (Uid uid : o.layers)
            if (Layer *l = scene.findLayer(uid); l && l->isDrawingLayer())
                layers.push_back(l);
    }

    QSet<QString> usedLayerNames;
    for (const Layer *l : layers) {
        QString base = sanitize(l->name);
        QString unique = base;
        for (int i = 2; usedLayerNames.contains(unique.toLower()); ++i)
            unique = QStringLiteral("%1_%2").arg(base).arg(i);
        usedLayerNames.insert(unique.toLower());

        QSet<QString> seen;
        QString prev;
        for (int f = first; f <= last; ++f) {
            const QString name = l->drawingNameAt(f);
            const bool newHold = name != prev;
            prev = name;
            if (name.isEmpty() || !l->findDrawing(name))
                continue;
            if (o.naming == CelNaming::ByDrawing) {
                if (seen.contains(name))
                    continue;
                seen.insert(name);
            } else if (!newHold) {
                continue;
            }
            CelPlan c;
            c.layer = l->uid;
            c.layerName = l->name;
            c.drawing = name;
            c.firstFrame = f;
            int len = 1;
            while (f + len <= last && l->drawingNameAt(f + len) == name)
                ++len;
            c.length = len;
            const QString stem = o.naming == CelNaming::ByDrawing
                ? celBaseName(unique, name, o.digits)
                : unique + QString::number(f + 1).rightJustified(std::clamp(o.digits, 1, 9), QLatin1Char('0'));
            const QString ext = celFormatExtension(o.format);
            switch (o.layout) {
            case CelLayout::Flat:
                c.relPath = stem + QLatin1Char('.') + ext;
                break;
            case CelLayout::FolderPerLayer:
                c.relPath = unique + QLatin1Char('/') + stem + QLatin1Char('.') + ext;
                break;
            case CelLayout::PaintMan: {
                const QString num = o.naming == CelNaming::ByDrawing
                    ? stem.mid(unique.size()).remove(QLatin1Char('_')) // The bare number
                    : QString::number(f + 1).rightJustified(std::clamp(o.digits, 1, 9), QLatin1Char('0'));
                c.relPath = unique + QLatin1Char('/') + (num.isEmpty() ? stem : num) + QLatin1Char('.') + ext;
                break;
            }
            }
            plan.push_back(c);
        }
    }
    return plan;
}

namespace {

QImage renderCel(const Scene &scene, const Layer &layer, const Drawing &drawing,
    const CelExportOptions &o, int frame)
{
    const QColor bg = o.alpha ? QColor(Qt::transparent) : scene.backgroundColor;
    QImage img;
    QTransform t;
    if (o.crop == CelCrop::Camera) {
        const QSize size(std::max(1, int(std::lround(scene.width * o.scale))),
            std::max(1, int(std::lround(scene.height * o.scale))));
        img = QImage(size, QImage::Format_ARGB32_Premultiplied);
        t = scene.cameraToOutput(frame, o.scale);
    } else {
        QRectF b = layer.worldTransform(frame).mapRect(drawing.bounds());
        if (b.isEmpty() || !std::isfinite(b.width()) || !std::isfinite(b.height())) {
            img = QImage(1, 1, QImage::Format_ARGB32_Premultiplied);
            img.fill(bg);
            return img;
        }
        b.adjust(-2, -2, 2, 2);
        const double w = std::min(16384.0, std::ceil(b.width() * o.scale));
        const double h = std::min(16384.0, std::ceil(b.height() * o.scale));
        img = QImage(QSize(int(w), int(h)), QImage::Format_ARGB32_Premultiplied);
        t.scale(o.scale, o.scale);
        t.translate(-b.left(), -b.top());
    }
    if (img.isNull())
        return img;
    img.fill(bg);
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);
    p.setTransform(t);
    Renderer::Options opt;
    opt.drawBackground = false;
    opt.output = true;
    opt.ignoreVisibility = true;
    const Layer *target = &layer;
    opt.filter = [target](const Layer &l) { return &l == target; };
    Renderer::drawLayer(p, scene, *scene.root, frame, opt);
    p.end();
    return img;
}

bool saveCel(const QImage &img, const CelExportOptions &o, const QString &path, QString *err)
{
    return writeFileAtomic(path, [&](const QString &tmp) {
        switch (o.format) {
        case CelFileFormat::Png:
            return img.save(tmp, "PNG");
        case CelFileFormat::Tga:
            return writeTga(img, tmp, o.tgaRle, true, err);
        case CelFileFormat::Tiff:
            return writeTiff16(img.convertToFormat(QImage::Format_RGBA64), tmp, o.alpha, true, err);
        }
        return false;
    });
}

} // namespace

bool exportCels(const Scene &scene, const CelExportOptions &o, const QString &dir,
    const CelProgressFn &progress, CelExportResult *result, QString *error, bool *cancelled)
{
    auto fail = [&](const QString &msg) {
        if (error)
            *error = msg;
        return false;
    };
    if (cancelled)
        *cancelled = false;
    if (dir.isEmpty())
        return fail(tr("Choose an output folder first."));
    if (!QDir().mkpath(dir))
        return fail(tr("Could not create the output folder."));
    const QVector<CelPlan> plan = planCels(scene, o);
    if (plan.isEmpty())
        return fail(tr("There are no exposed drawings to export."));
    CelExportResult local;
    local.cels = plan;
    const QDir root(dir);

    int done = 0;
    for (const CelPlan &c : plan) {
        const Layer *l = scene.findLayer(c.layer);
        const Drawing *d = l ? l->findDrawing(c.drawing) : nullptr;
        if (!d)
            continue;
        const QImage img = renderCel(scene, *l, *d, o, c.firstFrame);
        const QString path = root.filePath(c.relPath);
        if (!QDir().mkpath(QFileInfo(path).absolutePath()))
            return fail(tr("Could not create the output folder."));
        QString err;
        if (img.isNull() || !saveCel(img, o, path, &err))
            return fail(err.isEmpty() ? tr("Could not write %1").arg(QDir::toNativeSeparators(path))
                                      : err);
        local.files << c.relPath;
        ++done;
        if (progress && !progress(done, int(plan.size()))) {
            if (cancelled)
                *cancelled = true;
            return false;
        }
    }

    // Timing: one CSV for the whole cut and, in the PaintMan layout, one per layer.
    // One row per exposure (hold) so the CSV reconstructs the full timing, including later
    // re-exposures of a drawing that is exported only once in ByDrawing mode.
    const int tlast = std::clamp(o.to < 0 ? scene.frameCount - 1 : o.to, 0, scene.frameCount - 1);
    const int tfirst = std::clamp(o.from, 0, tlast);
    auto csvFor = [&](Uid only) {
        QByteArray csv = "layer,drawing,frame,length,file\n";
        QSet<Uid> doneLayers;
        for (const CelPlan &pc : plan) {
            if ((only && pc.layer != only) || doneLayers.contains(pc.layer))
                continue;
            doneLayers.insert(pc.layer);
            const Layer *l = scene.findLayer(pc.layer);
            if (!l)
                continue;
            QString prev;
            for (int f = tfirst; f <= tlast; ++f) {
                const QString name = l->drawingNameAt(f);
                const bool newHold = name != prev;
                prev = name;
                if (!newHold || name.isEmpty() || !l->findDrawing(name))
                    continue;
                QString file;
                for (const CelPlan &c : plan)
                    if (c.layer == pc.layer
                        && (o.naming == CelNaming::ByDrawing ? c.drawing == name : c.firstFrame == f)) {
                        file = c.relPath;
                        break;
                    }
                int len = 1;
                while (f + len <= tlast && l->drawingNameAt(f + len) == name)
                    ++len;
                csv += (csvField(pc.layerName) + QLatin1Char(',') + csvField(name) + QLatin1Char(',')
                    + QString::number(f + 1) + QLatin1Char(',') + QString::number(len)
                    + QLatin1Char(',') + csvField(file) + QLatin1Char('\n'))
                           .toUtf8();
            }
        }
        return csv;
    };
    if (o.writeCsv || o.layout == CelLayout::PaintMan) {
        if (!writeText(root.filePath(QStringLiteral("timing.csv")), csvFor(0)))
            return fail(tr("Could not write the timing file."));
        local.files << QStringLiteral("timing.csv");
    }
    if (o.layout == CelLayout::PaintMan) {
        QSet<Uid> seenLayers;
        for (const CelPlan &c : plan) {
            if (seenLayers.contains(c.layer))
                continue;
            seenLayers.insert(c.layer);
            const QString folder = c.relPath.section(QLatin1Char('/'), 0, 0);
            const QString rel = folder + QLatin1Char('/') + folder + QStringLiteral(".csv");
            if (!writeText(root.filePath(rel), csvFor(c.layer)))
                return fail(tr("Could not write the timing file."));
            local.files << rel;
        }
    }
    if (o.writeXdts || o.layout == CelLayout::PaintMan) {
        const QString name = (scene.name.trimmed().isEmpty() ? QStringLiteral("cut") : sanitize(scene.name))
            + QStringLiteral(".xdts");
        if (!writeText(root.filePath(name), xdts::write(scene)))
            return fail(tr("Could not write the XDTS file."));
        local.files << name;
    }
    if (result)
        *result = local;
    return true;
}

} // namespace wp::io
