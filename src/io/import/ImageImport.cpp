#include "io/import/ImageImport.h"

#include "core/Document.h"

#include <QCoreApplication>
#include <QFileInfo>
#include <QImageReader>
#include <QPainter>
#include <QSvgRenderer>

#include <algorithm>

namespace wp::io {

namespace {

QString tr(const char *s)
{
    return QCoreApplication::translate("wp::io::Import", s);
}

bool isSvg(const QString &path)
{
    const QString s = QFileInfo(path).suffix().toLower();
    return s == QLatin1String("svg") || s == QLatin1String("svgz");
}

Drawing makeBitmapDrawing(const QString &name, const QImage &image, ArtLayer art, double scale)
{
    Drawing d;
    d.name = name;
    BitmapCanvas &bc = d.layer(art).bitmap;
    bc.setImage(image.convertToFormat(QImage::Format_ARGB32_Premultiplied));
    bc.scale = scale;
    bc.origin = QPointF(-image.width() * scale / 2.0, -image.height() * scale / 2.0);
    return d;
}

double fitScale(const QImage &img, const QRectF &camera, const ImageImportOptions &o, bool svg)
{
    if (!o.fitToCamera || svg || img.isNull())
        return 1.0;
    return std::min(camera.width() / img.width(), camera.height() / img.height());
}

std::unique_ptr<Layer> makeLayer(Document *doc, const QString &name, const ImageImportOptions &o)
{
    auto layer = std::make_unique<Layer>(
        LayerType::Drawing, doc->scene().uniqueLayerName(name.isEmpty() ? tr("Image") : name));
    layer->artMode[size_t(int(o.artLayer))] = ArtMode::Bitmap;
    return layer;
}

// Where Document::addLayer would put a new layer (above the current one).
void insertionPoint(Document *doc, Uid *parent, int *index)
{
    Layer *cur = doc->currentLayer();
    if (cur && cur->parent) {
        *parent = cur->parent->uid;
        *index = cur->indexInParent();
    } else {
        *parent = doc->rootLayer()->uid;
        *index = 0;
    }
}

} // namespace

QStringList supportedImageSuffixes()
{
    QStringList out;
    for (const QByteArray &f : QImageReader::supportedImageFormats()) {
        const QString s = QString::fromLatin1(f).toLower();
        if (!out.contains(s))
            out << s;
    }
    for (const QString &s : { QStringLiteral("svg"), QStringLiteral("svgz") })
        if (!out.contains(s))
            out << s;
    return out;
}

QString imageFileFilter()
{
    QStringList globs;
    for (const QString &s : supportedImageSuffixes())
        globs << QStringLiteral("*.") + s;
    return tr("Images (%1);;All files (*)").arg(globs.join(QLatin1Char(' ')));
}

bool isSupportedImageFile(const QString &path)
{
    return supportedImageSuffixes().contains(QFileInfo(path).suffix().toLower());
}

namespace {
// Locale-independent natural comparison: digit runs compare by value.
int naturalCompare(const QString &a, const QString &b)
{
    int i = 0, j = 0;
    while (i < a.size() && j < b.size()) {
        if (a[i].isDigit() && b[j].isDigit()) {
            int si = i, sj = j;
            while (si < a.size() && a[si] == QLatin1Char('0'))
                ++si;
            while (sj < b.size() && b[sj] == QLatin1Char('0'))
                ++sj;
            int ei = si, ej = sj;
            while (ei < a.size() && a[ei].isDigit())
                ++ei;
            while (ej < b.size() && b[ej].isDigit())
                ++ej;
            if (ei - si != ej - sj)
                return (ei - si) < (ej - sj) ? -1 : 1;
            const int c = QStringView(a).mid(si, ei - si).compare(QStringView(b).mid(sj, ej - sj));
            if (c)
                return c < 0 ? -1 : 1;
            i = ei;
            j = ej;
        } else {
            const QChar x = a[i].toLower(), y = b[j].toLower();
            if (x != y)
                return x < y ? -1 : 1;
            ++i;
            ++j;
        }
    }
    return (a.size() - i) == (b.size() - j) ? 0 : ((a.size() - i) < (b.size() - j) ? -1 : 1);
}
} // namespace

QStringList naturalSorted(const QStringList &paths)
{
    QStringList out = paths;
    std::stable_sort(out.begin(), out.end(), [](const QString &a, const QString &b) {
        return naturalCompare(QFileInfo(a).fileName(), QFileInfo(b).fileName()) < 0;
    });
    return out;
}

QImage loadImageFile(const QString &path, const QSize &svgBounds, QString *error)
{
    QImage img;
    if (isSvg(path)) {
        QSvgRenderer r(path);
        if (r.isValid()) {
            QSize s = r.defaultSize();
            if (s.isEmpty())
                s = svgBounds;
            s = s.scaled(svgBounds.isEmpty() ? QSize(1024, 1024) : svgBounds, Qt::KeepAspectRatio);
            if (s.width() > 0 && s.height() > 0) {
                img = QImage(s, QImage::Format_ARGB32_Premultiplied);
                img.fill(Qt::transparent);
                QPainter p(&img);
                p.setRenderHint(QPainter::Antialiasing, true);
                r.render(&p);
            }
        }
    } else {
        QImageReader reader(path);
        reader.setAutoTransform(true);
        img = reader.read();
    }
    if (img.isNull() && error)
        *error = tr("Could not read the image \"%1\".").arg(QFileInfo(path).fileName());
    return img;
}

Layer *importImageAsLayer(
    Document *doc, const QString &path, const ImageImportOptions &options, QString *error)
{
    if (!doc)
        return nullptr;
    const QRectF cam = doc->scene().cameraRect();
    const QImage img = loadImageFile(path, cam.size().toSize(), error);
    if (img.isNull())
        return nullptr;

    auto layer = makeLayer(doc, QFileInfo(path).completeBaseName(), options);
    layer->exposure.resize(doc->scene().frameCount);
    Uid parent = 0;
    int index = 0;
    insertionPoint(doc, &parent, &index);

    doc->beginMacro(QCoreApplication::translate("wp::io::Import", "Import Image"));
    Layer *l = doc->insertLayer(std::move(layer), parent, index, tr("Import Image"));
    if (l) {
        const double s = fitScale(img, cam, options, isSvg(path));
        const QString name = QStringLiteral("1");
        doc->setDrawing(l->uid, makeBitmapDrawing(name, img, options.artLayer, s), tr("Import Image"));
        QVector<QString> exposure(doc->scene().frameCount, name);
        doc->setExposure(l->uid, exposure, tr("Import Image"));
        doc->setCurrentArtLayer(options.artLayer);
    }
    doc->endMacro();
    return l;
}

Layer *placeImage(Document *doc, const QImage &image, const QString &name, const ImageImportOptions &options)
{
    if (!doc || image.isNull())
        return nullptr;
    const Scene &scene = doc->scene();
    const QRectF page = scene.cameraMatrixAt(doc->currentFrame()).mapRect(scene.cameraRect());
    double scale = 1;
    if (options.fillWidth)
        scale = page.width() / image.width();
    else if (options.fitToCamera)
        scale = std::min({ 1.0, page.width() / image.width(), page.height() / image.height() });

    auto layer = makeLayer(doc, name, options);
    layer->exposure.resize(scene.frameCount);
    Uid parent = 0;
    int index = 0;
    insertionPoint(doc, &parent, &index);
    doc->beginMacro(tr("Import Image"));
    Layer *l = doc->insertLayer(std::move(layer), parent, index, tr("Import Image"));
    if (l) {
        const QString cel = QStringLiteral("1");
        Drawing d = makeBitmapDrawing(cel, image.convertToFormat(QImage::Format_ARGB32_Premultiplied),
            options.artLayer, scale);
        // The layer may lie in a group that is moved.
        const QPointF middle = l->worldTransform(doc->currentFrame()).inverted().map(options.at.value_or(page.center()));
        d.layer(options.artLayer).bitmap.origin += middle;
        doc->setDrawing(l->uid, d, tr("Import Image"));
        doc->setExposure(l->uid, QVector<QString>(scene.frameCount, cel), tr("Import Image"));
        doc->setCurrentArtLayer(options.artLayer);
    }
    doc->endMacro();
    return l;
}

Layer *importImageSequence(Document *doc, const QStringList &files, const ImageImportOptions &options,
    bool extendScene, QString *error)
{
    if (!doc || files.isEmpty())
        return nullptr;
    const QRectF cam = doc->scene().cameraRect();
    const int count = files.size();
    const int useCount = extendScene ? count : std::min(count, doc->scene().frameCount);

    QVector<QImage> images;
    QStringList used;
    for (int i = 0; i < files.size() && images.size() < useCount; ++i) {
        QString err;
        const QImage img = loadImageFile(files[i], cam.size().toSize(), &err);
        if (img.isNull()) {
            if (error)
                *error = err;
            return nullptr;
        }
        images.push_back(img);
        used << files[i];
    }
    if (images.isEmpty())
        return nullptr;

    auto layer = makeLayer(doc, [&]() {
        // Common prefix of the first file's name without trailing digits/separators.
        QString base = QFileInfo(used.first()).completeBaseName();
        while (!base.isEmpty() && (base.back().isDigit() || base.back() == QLatin1Char('_')
                                      || base.back() == QLatin1Char('-') || base.back() == QLatin1Char('.')
                                      || base.back() == QLatin1Char(' ')))
            base.chop(1);
        return base;
    }(), options);

    Uid parent = 0;
    int index = 0;
    insertionPoint(doc, &parent, &index);

    doc->beginMacro(tr("Import Image Sequence"));
    if (extendScene && images.size() > doc->scene().frameCount) {
        const Scene &sc = doc->scene();
        doc->setSceneSettings(sc.width, sc.height, sc.fps, int(images.size()), sc.backgroundColor);
    }
    layer->exposure.resize(doc->scene().frameCount);
    Layer *l = doc->insertLayer(std::move(layer), parent, index, tr("Import Image Sequence"));
    if (l) {
        QVector<QString> exposure(doc->scene().frameCount);
        for (int i = 0; i < images.size(); ++i) {
            const QString name = QString::number(i + 1);
            const double s = fitScale(images[i], cam, options, isSvg(used[i]));
            doc->setDrawing(l->uid, makeBitmapDrawing(name, images[i], options.artLayer, s),
                tr("Import Image Sequence"));
            if (i < exposure.size())
                exposure[i] = name;
        }
        doc->setExposure(l->uid, exposure, tr("Import Image Sequence"));
        doc->setCurrentArtLayer(options.artLayer);
    }
    doc->endMacro();
    return l;
}

} // namespace wp::io
