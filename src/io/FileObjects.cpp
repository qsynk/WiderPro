#include "io/FileObjects.h"

#include "io/import/ImageImport.h"
#include "io/psd/PsdScene.h"

#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>

namespace wp::io {

BitmapCanvas readFileObject(const QString &path, QSize canvas, QString *error)
{
    const auto suffix = QFileInfo(path).suffix().toLower();
    QImage image;
    QPointF origin;
    if (suffix == QLatin1String("psd") || suffix == QLatin1String("psb")) {
        psd::PsdDocument source;
        if (!psd::readPsdFile(path, &source, error))
            return { };
        if (source.merged.isNull()) {
            Document flattened;
            PsdImportOptions options;
            options.mode = PsdImportMode::Flatten;
            if (!importPsdDocument(&flattened, source, { }, options, nullptr, error))
                return { };
            const auto *d = flattened.currentDrawing();
            return d ? d->layer(options.artLayer).bitmap : BitmapCanvas();
        }
        image = source.merged;
    } else {
        image = loadImageFile(path, canvas, error);
    }
    if (image.isNull())
        return { };
    origin = QPointF(-image.width() / 2.0, -image.height() / 2.0);
    return { image.convertToFormat(QImage::Format_ARGB32_Premultiplied), origin, 1.0 };
}

Layer *insertFileObject(Document &doc, const QString &path, const BitmapCanvas &bitmap)
{
    if (path.isEmpty() || bitmap.isNull())
        return nullptr;
    auto layer = std::make_unique<Layer>(
        LayerType::Drawing, doc.scene().uniqueLayerName(QFileInfo(path).completeBaseName()));
    layer->fileSource = QFileInfo(path).absoluteFilePath();
    layer->fileDrawing = QStringLiteral("1");
    Drawing &drawing = layer->drawings[layer->fileDrawing];
    drawing.name = layer->fileDrawing;
    drawing.layer(ArtLayer::Colour).bitmap = bitmap;
    layer->exposure.fill(layer->fileDrawing, doc.scene().frameCount);
    const auto *cur = doc.currentLayer();
    return doc.insertLayer(std::move(layer), cur && cur->parent ? cur->parent->uid : 0,
        cur ? cur->indexInParent() : 0, QObject::tr("Import File Object"));
}

bool replaceFileObject(Document &doc, Uid uid, const QString &path, const BitmapCanvas &bitmap)
{
    const Layer *layer = doc.layer(uid);
    if (!layer || layer->isEffectivelyLocked() || path.isEmpty() || bitmap.isNull()
        || layer->fileSource.isEmpty() || !layer->findDrawing(layer->fileDrawing))
        return false;
    Drawing d = *layer->findDrawing(layer->fileDrawing);
    auto &target = d.layer(ArtLayer::Colour).bitmap;
    const QPointF centre = target.bounds().center();
    const auto scale = layer->fileScale;
    target = bitmap;
    target.origin = centre + bitmap.origin * scale;
    target.scale *= scale;
    const auto fullPath = QFileInfo(path).absoluteFilePath();
    const auto text = QObject::tr("Reload File Object");
    doc.beginMacro(text);
    doc.setDrawing(uid, d, text);
    if (layer->fileSource != fullPath)
        doc.modifyLayer(uid, text, [&](Layer &l) { l.fileSource = fullPath; });
    doc.endMacro();
    return true;
}

QStringList linkedFileSources(const Scene &scene)
{
    QStringList sources;
    const auto scan = [&](const Scene &s) {
        for (const auto *l : s.drawingLayers()) {
            if (!l->fileSource.isEmpty())
                sources.append(l->fileSource);
        }
    };
    scan(scene);
    for (const auto &[name, s] : scene.otherTimelines)
        scan(*s);
    sources.removeDuplicates();
    return sources;
}

LinkedFiles checkLinkedFiles(const QStringList &sources, const QString &projectPath)
{
    // The server of a UNC path, or an empty string for any other path.
    const auto server = [](QString path) {
        path.replace(QLatin1Char('\\'), QLatin1Char('/'));
        return path.startsWith(QLatin1String("//")) ? path.section(QLatin1Char('/'), 2, 2)
                                                    : QString();
    };
    const QString own = server(projectPath);
    LinkedFiles result;
    for (const auto &source : sources) {
        const QString host = server(source);
        if (!host.isEmpty() && host.compare(own, Qt::CaseInsensitive) != 0)
            result.unchecked.append(source);
        else if (!QFileInfo(source).isFile())
            result.missing.append(source);
    }
    return result;
}

QStringList missingFileObjects(const Scene &scene)
{
    return checkLinkedFiles(linkedFileSources(scene), { }).missing;
}

QString nextSavePath(const QString &current)
{
    if (current.isEmpty())
        return { };
    const QFileInfo file(current);
    QString base = file.completeBaseName();
    static const QRegularExpression suffix(QStringLiteral("_([0-9]+)$"));
    const auto match = suffix.match(base);
    QString digits = QStringLiteral("000");
    if (match.hasMatch()) {
        digits = match.captured(1).rightJustified(3, QLatin1Char('0'));
        base.truncate(match.capturedStart());
    }
    // Increment as text so even a long production number cannot wrap around.
    for (;;) {
        int i = int(digits.size()) - 1;
        while (i >= 0 && digits.at(i) == QLatin1Char('9'))
            digits[i--] = QLatin1Char('0');
        if (i < 0)
            digits.prepend(QLatin1Char('1'));
        else
            digits[i] = QChar(digits.at(i).unicode() + 1);
        const auto path = file.absoluteDir().filePath(
            base + QLatin1Char('_') + digits + QStringLiteral(".wpro"));
        if (!QFileInfo::exists(path) && !QFileInfo(path).isSymLink())
            return path;
    }
}

} // namespace wp::io
