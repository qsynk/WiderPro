#include "panels/library/LibraryOps.h"

#include "app/Preferences.h"
#include "core/Document.h"
#include "io/ProjectIO.h"
#include "render/Renderer.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>

#include <algorithm>

namespace wp::library {

namespace {

QString tr(const char *s)
{
    return QCoreApplication::translate("wp::Library", s);
}

const Layer *firstDrawingLayer(const Layer &l)
{
    if (l.isDrawingLayer() && !l.drawings.empty())
        return &l;
    for (const auto &c : l.children)
        if (const Layer *f = firstDrawingLayer(*c))
            return f;
    return nullptr;
}

QImage render(const Layer &layer, const PaletteList &palettes, const QSize &size)
{
    const Layer *dl = firstDrawingLayer(layer);
    if (!dl)
        return {};
    const Drawing *d = nullptr;
    // Prefer the drawing exposed first, else the first by name.
    for (const QString &n : dl->exposure)
        if (!n.isEmpty() && (d = dl->findDrawing(n)))
            break;
    if (!d) {
        const QStringList names = dl->drawingNames();
        if (!names.isEmpty())
            d = dl->findDrawing(names.first());
    }
    if (!d)
        return {};
    return Renderer::renderThumbnail(*dl, *d, palettes, size, QColor(245, 245, 245));
}

void fitExposure(Layer &l, int frames)
{
    if (l.isDrawingLayer())
        l.resizeExposure(frames);
    for (const auto &c : l.children)
        fitExposure(*c, frames);
}

} // namespace

QString ensureLibraryFolder()
{
    const QString folder = Preferences::instance()->libraryFolder();
    QDir().mkpath(folder);
    return folder;
}

QString sanitizedFileName(const QString &name)
{
    QString out;
    for (const QChar c : name.trimmed()) {
        if (c.isLetterOrNumber() || c == QLatin1Char(' ') || c == QLatin1Char('-')
            || c == QLatin1Char('_') || c == QLatin1Char('.') || c == QLatin1Char('(')
            || c == QLatin1Char(')'))
            out += c;
        else
            out += QLatin1Char('_');
    }
    while (out.startsWith(QLatin1Char('.')))
        out.remove(0, 1);
    return out.trimmed();
}

QString thumbnailPath(const QString &templatePath)
{
    const QFileInfo fi(templatePath);
    return fi.dir().filePath(fi.completeBaseName() + QStringLiteral(".png"));
}

QImage templateThumbnail(const QString &templatePath, const QSize &size)
{
    const QString thumb = thumbnailPath(templatePath);
    const QFileInfo tfi(templatePath), pfi(thumb);
    if (pfi.exists() && pfi.lastModified() >= tfi.lastModified()) {
        QImage cached(thumb);
        if (!cached.isNull())
            return cached;
    }
    PaletteList palettes;
    const std::unique_ptr<Layer> layer = io::loadTemplate(templatePath, &palettes);
    if (!layer)
        return {};
    const QImage img = render(*layer, palettes, size);
    if (!img.isNull())
        img.save(thumb, "PNG");
    return img;
}

QString saveLayerToLibrary(const Document *doc, const Layer &layer, const QString &folder,
    const QString &name, QString *error)
{
    const QString clean = sanitizedFileName(name);
    if (clean.isEmpty()) {
        if (error)
            *error = tr("Please enter a valid name.");
        return {};
    }
    QDir().mkpath(folder);
    const QString path
        = QDir(folder).filePath(clean + QLatin1Char('.') + QLatin1String(io::kTemplateExtension));
    if (!io::saveTemplate(layer, doc->scene().palettes, path, error))
        return {};
    QFile::remove(thumbnailPath(path));
    templateThumbnail(path, QSize(160, 120));
    return path;
}

Layer *insertTemplate(Document *doc, const QString &path, QString *error)
{
    if (!doc)
        return nullptr;
    PaletteList incoming;
    std::unique_ptr<Layer> layer = io::loadTemplate(path, &incoming, error);
    if (!layer)
        return nullptr;

    std::unique_ptr<Layer> copy = layer->clone(true);
    copy->name = doc->scene().uniqueLayerName(copy->name);
    fitExposure(*copy, doc->scene().frameCount);

    doc->beginMacro(tr("Insert from Library"));
    doc->modifyPalettes(tr("Merge Palettes"), [&](PaletteList &list) {
        for (const Palette &p : incoming.palettes) {
            Palette *existing = list.findPalette(p.uid);
            if (!existing) {
                list.palettes.push_back(p);
                continue;
            }
            for (const Swatch &s : p.swatches)
                if (!existing->find(s.id))
                    existing->swatches.push_back(s);
        }
    });

    Uid parent = doc->rootLayer()->uid;
    int index = 0;
    if (Layer *cur = doc->currentLayer(); cur && cur->parent) {
        parent = cur->parent->uid;
        index = cur->indexInParent();
    }
    Layer *inserted = doc->insertLayer(std::move(copy), parent, index, tr("Insert from Library"));
    doc->endMacro();
    if (inserted)
        doc->setCurrentLayer(inserted->uid);
    return inserted;
}

} // namespace wp::library
