#include "panels/library/Materials.h"

#include "app/DropTarget.h"
#include "app/space/SpaceInsert.h"
#include "comic/Tone.h"
#include "core/BrushLibrary.h"
#include "core/Document.h"
#include "core/Scene.h"
#include "io/NodeJson.h"
#include "io/ProjectIO.h"
#include "io/brushes/BrushImport.h"
#include "io/import/ImageImport.h"
#include "io/package/ZipFile.h"
#include "panels/library/LibraryOps.h"

#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>
#include <QSaveFile>
#include <QSet>

#include <algorithm>

namespace wp::library {

namespace {

    QString tr(const char *s) { return QCoreApplication::translate("wp::Library", s); }

    constexpr const char *kTags = ".materials.json";
    constexpr qint64 kLargest = 512LL * 1024 * 1024; // Of one file in a pack

    bool fail(QString *error, const QString &text)
    {
        if (error)
            *error = text;
        return false;
    }

    QString relative(const QString &root, const QString &path) { return QDir(root).relativeFilePath(path); }

    QJsonObject readTags(const QString &root)
    {
        QFile f(QDir(root).filePath(QLatin1String(kTags)));
        if (!f.open(QIODevice::ReadOnly) || f.size() > 16 * 1024 * 1024)
            return {};
        return QJsonDocument::fromJson(f.readAll()).object();
    }

    void writeTags(const QString &root, const QJsonObject &all)
    {
        QSaveFile f(QDir(root).filePath(QLatin1String(kTags)));
        if (f.open(QIODevice::WriteOnly)) {
            f.write(QJsonDocument(all).toJson(QJsonDocument::Compact));
            f.commit();
        }
    }

    // The picture kept beside a layer template is not a material.
    bool isTemplatePicture(const QFileInfo &fi)
    {
        return fi.suffix().compare(QLatin1String("png"), Qt::CaseInsensitive) == 0
            && QFileInfo::exists(fi.dir().filePath(
                fi.completeBaseName() + QLatin1Char('.') + QLatin1String(io::kTemplateExtension)));
    }

    QString freeFile(const QString &dir, const QString &base, const QString &suffix)
    {
        const auto at = [&](int n) {
            return QDir(dir).filePath(
                (n > 1 ? QStringLiteral("%1 %2").arg(base).arg(n) : base) + QLatin1Char('.') + suffix);
        };
        int n = 1;
        while (QFileInfo::exists(at(n)))
            ++n;
        return at(n);
    }

    bool writeJson(const QString &file, const QJsonObject &o, QString *error)
    {
        QSaveFile f(file);
        if (!f.open(QIODevice::WriteOnly) || f.write(QJsonDocument(o).toJson()) < 0 || !f.commit())
            return fail(error, tr("Could not write the file."));
        return true;
    }

    QJsonObject readJson(const QString &file)
    {
        QFile f(file);
        if (!f.open(QIODevice::ReadOnly) || f.size() > 16 * 1024 * 1024)
            return {};
        return QJsonDocument::fromJson(f.readAll()).object();
    }

} // namespace

std::optional<Entry::Kind> kindOfFile(const QString &path)
{
    const QString s = QFileInfo(path).suffix().toLower();
    if (s == QLatin1String(kSymbolExtension))
        return Entry::Kind::SymbolFile;
    if (s == QLatin1String(io::kTemplateExtension))
        return Entry::Kind::TemplateFile;
    if (s == QLatin1String(io::kPaletteExtension))
        return Entry::Kind::Palette;
    if (s == QLatin1String(kToneExtension))
        return Entry::Kind::Tone;
    if (s == QLatin1String(kLookExtension))
        return Entry::Kind::Look;
    if (space::isModelFile(path))
        return Entry::Kind::Model;
    if (isBrushFile(path))
        return Entry::Kind::Brush;
    if (io::isSupportedImageFile(path))
        return Entry::Kind::Picture;
    return {};
}

QString groupOf(Entry::Kind kind)
{
    switch (kind) {
    case Entry::Kind::Folder:
        return {};
    case Entry::Kind::Picture:
        return QStringLiteral("pictures");
    case Entry::Kind::Tone:
        return QStringLiteral("tones");
    case Entry::Kind::Brush:
        return QStringLiteral("brushes");
    case Entry::Kind::Palette:
        return QStringLiteral("palettes");
    case Entry::Kind::Model:
        return QStringLiteral("models");
    case Entry::Kind::Look:
        return QStringLiteral("looks");
    default:
        return QStringLiteral("symbols");
    }
}

QStringList groups()
{
    return { QStringLiteral("symbols"), QStringLiteral("pictures"), QStringLiteral("tones"),
        QStringLiteral("brushes"), QStringLiteral("palettes"), QStringLiteral("models"), QStringLiteral("looks") };
}

QString groupName(const QString &group)
{
    const int at = int(groups().indexOf(group));
    const QStringList names { tr("Symbols"), tr("Pictures"), tr("Tones"), tr("Brushes"), tr("Palettes"),
        tr("3D"), tr("Looks") };
    return at < 0 ? tr("All") : names[at];
}

QVector<Entry> allEntries(const QString &root, const QString &dir)
{
    Q_UNUSED(root)
    QVector<Entry> out;
    QDirIterator it(dir, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext() && out.size() < 5000) {
        it.next();
        const QFileInfo fi = it.fileInfo();
        if (const auto kind = kindOfFile(fi.fileName()); kind && !isTemplatePicture(fi))
            out << Entry { *kind, fi.completeBaseName(), fi.absoluteFilePath(), 0, {}, 0 };
    }
    std::sort(out.begin(), out.end(), [](const Entry &a, const Entry &b) {
        const int c = a.name.compare(b.name, Qt::CaseInsensitive);
        return c != 0 ? c < 0 : a.path < b.path;
    });
    return out;
}

QStringList tags(const QString &root, const QString &path)
{
    QStringList out;
    for (const QJsonValue &v : readTags(root).value(relative(root, path)).toArray())
        out << v.toString();
    return out;
}

void setTags(const QString &root, const QString &path, const QStringList &list)
{
    QStringList clean;
    for (const QString &t : list)
        if (const QString s = t.trimmed().left(40); !s.isEmpty() && !clean.contains(s, Qt::CaseInsensitive))
            clean << s;
    QJsonObject all = readTags(root);
    if (clean.isEmpty())
        all.remove(relative(root, path));
    else
        all.insert(relative(root, path), QJsonArray::fromStringList(clean));
    writeTags(root, all);
}

void moved(const QString &root, const QString &from, const QString &to)
{
    const QString old = relative(root, from), now = to.isEmpty() ? QString() : relative(root, to);
    QJsonObject all = readTags(root);
    bool changed = false;
    for (const QString &key : all.keys())
        if (key == old || key.startsWith(old + QLatin1Char('/'))) {
            const QJsonValue v = all.take(key);
            if (!now.isEmpty())
                all.insert(now + key.mid(old.size()), v);
            changed = true;
        }
    if (changed)
        writeTags(root, all);
    const QString star = QStringLiteral("file:") + from;
    if (isFavourite(star)) {
        setFavourite(star, false);
        if (!to.isEmpty())
            setFavourite(QStringLiteral("file:") + to, true);
    }
}

bool matches(const QString &root, const Entry &entry, const QString &text)
{
    if (text.isEmpty() || entry.name.contains(text, Qt::CaseInsensitive))
        return true;
    if (entry.path.isEmpty() || entry.kind == Entry::Kind::Symbol)
        return false;
    const QStringList list = tags(root, entry.path);
    return std::any_of(list.cbegin(), list.cend(),
        [&](const QString &t) { return t.contains(text, Qt::CaseInsensitive); });
}

QImage materialPicture(const Entry &entry, const QSize &size)
{
    if (entry.kind == Entry::Kind::Picture) {
        const QImage img = io::loadImageFile(entry.path, size);
        return img.isNull() ? img : img.scaled(size, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    }
    if (entry.kind == Entry::Kind::Palette) {
        Palette p;
        if (!io::loadPalette(entry.path, &p) || p.swatches.isEmpty())
            return {};
        QImage img(size, QImage::Format_ARGB32_Premultiplied);
        img.fill(Qt::white);
        QPainter painter(&img);
        const int n = std::min(int(p.swatches.size()), 24);
        const int columns = std::max(1, int(std::ceil(std::sqrt(n * 1.5))));
        const int rows = (n + columns - 1) / columns;
        for (int i = 0; i < n; ++i)
            painter.fillRect(QRectF((i % columns) * double(size.width()) / columns,
                                 (i / columns) * double(size.height()) / rows,
                                 double(size.width()) / columns, double(size.height()) / rows)
                                 .adjusted(1, 1, -1, -1),
                p.swatches[i].color);
        return img;
    }
    if (entry.kind == Entry::Kind::Tone) {
        const QJsonObject o = readJson(entry.path);
        if (o.isEmpty())
            return {};
        comic::Tone tone = comic::Tone::fromJson(o);
        QImage img(size, QImage::Format_ARGB32_Premultiplied);
        img.fill(qPremultiply(qRgba(128, 128, 128, 255)));
        // Coarse enough to be seen this small.
        tone.lpi = std::min(tone.lpi, tone.dpi / 10);
        if (tone.density < 0)
            tone.density = 40;
        comic::applyTone(img, tone, QTransform());
        QImage paper(size, QImage::Format_ARGB32_Premultiplied);
        paper.fill(Qt::white);
        QPainter(&paper).drawImage(0, 0, img);
        return paper;
    }
    return {};
}

bool use(Document &doc, const Entry &entry, const QPointF *stage, QString *error, Layer **made)
{
    switch (entry.kind) {
    case Entry::Kind::Picture: {
        AppContext ctx { &doc };
        QString why;
        if (!DropTarget::placeFiles(ctx, { entry.path }, DropTarget::Several::Layers, stage, &why))
            return fail(error, why);
        if (made)
            *made = doc.currentLayer();
        return true;
    }
    case Entry::Kind::Palette: {
        Palette p;
        if (!io::loadPalette(entry.path, &p, error))
            return false;
        for (const Palette &have : std::as_const(doc.scene().palettes.palettes))
            if (have.uid == p.uid)
                return fail(error, tr("The project has this palette already."));
        doc.modifyPalettes(tr("Add Palette"), [&p](PaletteList &list) { list.palettes.push_back(p); });
        return true;
    }
    case Entry::Kind::Tone: {
        const QJsonObject o = readJson(entry.path);
        if (o.isEmpty())
            return fail(error, tr("This is not a tone."));
        const Uid uid = comic::addToneLayer(doc, comic::Tone::fromJson(o));
        if (made)
            *made = doc.layer(uid);
        return uid != 0 || fail(error, tr("No tone layer could be made here."));
    }
    case Entry::Kind::Look: {
        const Look look = io::lookFromJson(readJson(entry.path));
        if (look.isEmpty())
            return fail(error, tr("This is not a look."));
        int group = 0;
        doc.modifyNodes(tr("Add Look"), [&](NodeGraph &g) {
            if (g.isEmpty())
                g = NodeGraph::fromLayers(doc.scene());
            group = looks::apply(g, look);
        });
        return group != 0 || fail(error, tr("The look has nowhere to go."));
    }
    case Entry::Kind::Brush: {
        const QStringList ids = BrushLibrary::instance()->importFile(entry.path, error);
        if (ids.isEmpty())
            return false;
        BrushLibrary::instance()->setCurrentPresetId(QStringLiteral("brush"), ids.first());
        return true;
    }
    default:
        return fail(error, tr("This cannot be used here."));
    }
}

QString keepMaterial(const Document &doc, const QString &what, const QString &dir, QString *error)
{
    QDir().mkpath(dir);
    const auto named = [&](const QString &name, const char *suffix) {
        const QString base = sanitizedFileName(name);
        return freeFile(dir, base.isEmpty() ? what : base, QLatin1String(suffix));
    };
    const Scene &scene = doc.scene();
    if (what == QLatin1String("palette")) {
        const Palette *p = nullptr;
        for (const Palette &palette : std::as_const(scene.palettes.palettes))
            for (const Swatch &s : palette.swatches)
                if (s.id == doc.currentColor() && !p)
                    p = &palette;
        if (!p && !scene.palettes.palettes.isEmpty())
            p = &scene.palettes.palettes.first();
        if (!p) {
            fail(error, tr("The project has no palette."));
            return {};
        }
        const QString file = named(p->name, io::kPaletteExtension);
        return io::savePalette(*p, file, error) ? file : QString();
    }
    if (what == QLatin1String("tone")) {
        const Layer *l = doc.currentLayer();
        const auto tone = l ? comic::toneOf(*l) : std::nullopt;
        if (!tone) {
            fail(error, tr("The current layer has no tone."));
            return {};
        }
        const QString file = named(l->name, kToneExtension);
        return writeJson(file, tone->toJson(), error) ? file : QString();
    }
    if (what == QLatin1String("look")) {
        QSet<int> all;
        for (const auto &node : scene.nodes.nodes)
            all.insert(node.id);
        const Look look = looks::from(scene.nodes, all, scene.name.isEmpty() ? tr("Look") : scene.name);
        if (look.isEmpty()) {
            fail(error, tr("This shot has no nodes that make a look."));
            return {};
        }
        const QString file = named(look.name, kLookExtension);
        return writeJson(file, io::lookToJson(look), error) ? file : QString();
    }
    if (what == QLatin1String("brush")) {
        BrushLibrary *lib = BrushLibrary::instance();
        const QString id = lib->currentPresetId(QStringLiteral("brush"), QStringLiteral("pen"));
        const BrushPreset *preset = lib->preset(id);
        if (!preset) {
            fail(error, tr("No brush is chosen."));
            return {};
        }
        const QString file = named(preset->name, "wpbrush");
        return lib->exportPreset(id, file, error) ? file : QString();
    }
    fail(error, tr("This cannot be kept."));
    return {};
}

int importFolder(const QString &from, const QString &dir)
{
    const QDir source(from);
    if (!source.exists() || QDir(dir).absolutePath().startsWith(source.absolutePath() + QLatin1Char('/')))
        return 0;
    const QString base = sanitizedFileName(source.dirName());
    QString into = QDir(dir).filePath(base.isEmpty() ? tr("Imported") : base);
    for (int n = 2; QFileInfo::exists(into); ++n)
        into = QDir(dir).filePath(QStringLiteral("%1 %2").arg(base).arg(n));
    int count = 0;
    QDirIterator it(from, QDir::Files | QDir::NoSymLinks, QDirIterator::Subdirectories);
    while (it.hasNext() && count < 5000) {
        const QString path = it.next();
        const bool picture = isTemplatePicture(it.fileInfo()); // Goes with its template
        if (!kindOfFile(path) && !picture)
            continue;
        const QString to = QDir(into).filePath(source.relativeFilePath(path));
        QDir().mkpath(QFileInfo(to).absolutePath());
        if (QFile::copy(path, to) && !picture)
            ++count;
    }
    return count;
}

int exportPack(const QString &root, const QString &dir, const QString &file, QString *error)
{
    QSaveFile out(file);
    if (!out.open(QIODevice::WriteOnly)) {
        fail(error, tr("Could not write the file."));
        return 0;
    }
    io::ZipWriter zip(&out);
    const QDir base(dir);
    QJsonObject kept;
    int count = 0;
    QDirIterator it(dir, QDir::Files | QDir::NoSymLinks, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString path = it.next();
        const bool picture = isTemplatePicture(it.fileInfo());
        if (!kindOfFile(path) && !picture)
            continue;
        QFile f(path);
        if (f.size() > kLargest || !f.open(QIODevice::ReadOnly)
            || !zip.add(QStringLiteral("materials/") + base.relativeFilePath(path), f.readAll())) {
            fail(error, tr("Could not pack %1.").arg(it.fileName()));
            return 0;
        }
        if (picture)
            continue;
        ++count;
        if (const QStringList list = tags(root, path); !list.isEmpty())
            kept.insert(base.relativeFilePath(path), QJsonArray::fromStringList(list));
    }
    if (!count) {
        fail(error, tr("There is nothing to pack here."));
        return 0;
    }
    if (!zip.add(QStringLiteral("tags.json"), QJsonDocument(kept).toJson()) || !zip.finish() || !out.commit()) {
        fail(error, tr("Could not write the file."));
        return 0;
    }
    return count;
}

int importPack(const QString &root, const QString &file, const QString &dir, QString *error)
{
    QFile in(file);
    io::ZipReader zip;
    if (!in.open(QIODevice::ReadOnly) || !zip.openBounded(&in, error))
        return 0;
    const QString base = sanitizedFileName(QFileInfo(file).completeBaseName());
    QString into = QDir(dir).filePath(base.isEmpty() ? tr("Imported") : base);
    for (int n = 2; QFileInfo::exists(into); ++n)
        into = QDir(dir).filePath(QStringLiteral("%1 %2").arg(base).arg(n));
    int count = 0;
    for (const QString &name : zip.names()) {
        if (!name.startsWith(QLatin1String("materials/")))
            continue;
        // Nothing may land outside the new folder.
        const QString rest = QDir::cleanPath(name.mid(10));
        if (rest.isEmpty() || QDir::isAbsolutePath(rest) || rest == QLatin1String("..")
            || rest.startsWith(QLatin1String("../")) || rest.contains(QLatin1Char('\\'))
            || rest.contains(QLatin1Char(':')))
            continue;
        const QString to = QDir(into).filePath(rest);
        QByteArray bytes;
        if (!zip.readBounded(name, &bytes, kLargest, error))
            return count;
        QDir().mkpath(QFileInfo(to).absolutePath());
        QFile out(to);
        if (!out.open(QIODevice::WriteOnly) || out.write(bytes) != bytes.size())
            continue;
        out.close();
        if (kindOfFile(to) && !isTemplatePicture(QFileInfo(to)))
            ++count;
    }
    QByteArray json;
    if (zip.contains(QStringLiteral("tags.json"))
        && zip.readBounded(QStringLiteral("tags.json"), &json, 16 * 1024 * 1024, error)) {
        const QJsonObject kept = QJsonDocument::fromJson(json).object();
        for (auto it = kept.begin(); it != kept.end(); ++it) {
            QStringList list;
            for (const QJsonValue &v : it.value().toArray())
                list << v.toString();
            const QString at = QDir(into).filePath(QDir::cleanPath(it.key()));
            if (QFileInfo::exists(at) && at.startsWith(into + QLatin1Char('/')))
                setTags(root, at, list);
        }
    }
    if (!count)
        fail(error, tr("There were no materials in that file."));
    return count;
}

} // namespace wp::library
