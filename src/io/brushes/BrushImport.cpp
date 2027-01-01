#include "io/brushes/BrushImport.h"

#include "core/BrushShapes.h"
#include "io/brushes/AbrReader.h"
#include "io/brushes/Plist.h"
#include "io/brushes/SutReader.h"
#include "io/package/ZipFile.h"

#include <QBuffer>
#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <algorithm>

namespace wp {

namespace {

    QString tr(const char *text) { return QCoreApplication::translate("wp::BrushImport", text); }

    QString lowerSuffix(const QString &name) { return QFileInfo(name).suffix().toLower(); }

    QString cleanName(const QString &name) { return name.trimmed().left(100); }

    QString stem(const QString &name) { return cleanName(QFileInfo(name).completeBaseName()); }

    bool isPicture(const QString &suffix)
    {
        static const QStringList kinds { "png", "jpg", "jpeg", "bmp", "tif", "tiff", "webp" };
        return kinds.contains(suffix);
    }

    BrushImport pictureBrush(const QByteArray &data, const QString &name)
    {
        BrushImport out;
        QByteArray copy = data;
        QBuffer buffer(&copy);
        buffer.open(QIODevice::ReadOnly);
        QImageReader reader(&buffer);
        const QSize size = reader.size();
        if (size.isValid() && qint64(size.width()) * size.height() > 64LL * 1024 * 1024) {
            out.error = tr("The picture is too large.");
            return out;
        }
        const QImage img = reader.read();
        if (img.isNull()) {
            out.error = tr("The picture could not be read.");
            return out;
        }
        BrushPreset p = BrushPreset::defaultPen();
        p.id.clear();
        p.name = stem(name);
        p.group = QString::fromLatin1(brushgroup::Decoration);
        p.tip.shape = BrushTip::Shape::Image;
        p.tip.image = shapeFromImage(img);
        p.spacing = 0.25;
        p.size = std::clamp(double(std::max(img.width(), img.height())), 8.0, 200.0);
        out.brushes.push_back(p);
        return out;
    }

    BrushImport abrBrushes(const QByteArray &data, const QString &name)
    {
        BrushImport out;
        const AbrFile abr = readAbr(data);
        if (abr.tips.isEmpty()) {
            out.error = abr.error;
            return out;
        }
        const QString group = stem(name);
        int n = 0;
        for (const AbrTip &tip : abr.tips) {
            ++n;
            BrushPreset p = BrushPreset::defaultPen();
            p.id.clear();
            p.name = tip.name.isEmpty() ? QStringLiteral("%1 %2").arg(group).arg(n) : cleanName(tip.name);
            p.group = group;
            p.spacing = tip.spacing > 0.0 ? std::clamp(tip.spacing, 0.02, 4.0) : 0.25;
            if (tip.image.isNull()) { // Computed by the program that saved it: a round tip
                p.size = std::clamp(tip.diameter, 1.0, 1000.0);
                p.tip.hardness = std::clamp(tip.hardness, 0.0, 1.0);
                p.tip.roundness = std::clamp(tip.roundness, 0.05, 1.0);
                p.tip.angle = std::clamp(tip.angle, -180.0, 180.0);
            } else {
                p.tip.shape = BrushTip::Shape::Image;
                p.tip.image = tip.image;
                p.size = std::clamp(double(std::max(tip.image.width(), tip.image.height())), 8.0, 300.0);
            }
            out.brushes.push_back(p);
        }
        if (abr.skippedBrushes > 0)
            out.note(tr("%1 damaged or oversized tips were left out.").arg(abr.skippedBrushes));
        out.note(tr("Only shape, size and spacing are read from this kind of file; how its brushes react "
                    "to the pen is set to size by pressure."));
        return out;
    }

    BrushImport sutBrushes(const QByteArray &data, const QString &name)
    {
        BrushImport out;
        const SutFile sut = readSut(data, stem(name));
        out.notes = sut.warnings.mid(0, 40);
        if (sut.brushes.isEmpty()) {
            out.error = sut.error;
            return out;
        }
        const bool group = lowerSuffix(name) == QLatin1String("sutg") || sut.brushes.size() > 1;
        for (const SutBrush &b : sut.brushes) {
            BrushPreset p = b.preset;
            if (group && b.folder.isEmpty())
                p.group = stem(name);
            out.brushes.push_back(p);
        }
        out.note(tr("Two-brush textures, watercolour edges and other special inks have no counterpart."));
        return out;
    }

    BrushImport ownBrushes(const QByteArray &data, const QString &name)
    {
        BrushImport out;
        const QJsonObject o = QJsonDocument::fromJson(data).object();
        if (o.value("format").toString() == QLatin1String("widerpro-brush-set")) {
            const QString group = cleanName(o.value("name").toString(stem(name)));
            const QJsonArray all = o.value("brushes").toArray();
            for (const QJsonValue &v : all) {
                if (out.brushes.size() >= brushimport::kMaxBrushes)
                    break;
                auto p = BrushPreset::fromJson(v.toObject(), &out.error);
                if (!p)
                    continue;
                p->id.clear();
                if (!group.isEmpty())
                    p->group = group;
                out.brushes.push_back(*p);
            }
            if (!out.brushes.isEmpty())
                out.error.clear();
            else if (out.error.isEmpty())
                out.error = tr("The brush set is empty.");
            return out;
        }
        if (auto p = BrushPreset::fromJson(o, &out.error))
            out.brushes.push_back(*p);
        return out;
    }

    // Whether the first entry of a ZIP is locked with a password.
    bool lockedZip(const QByteArray &data)
    {
        return data.size() > 8 && data.startsWith("PK\x03\x04") && (uchar(data[6]) & 1);
    }

    // Any ZIP: an archived brush, a set of them, a bundle, or just brush files.
    BrushImport zipBrushes(const QByteArray &data, const QString &name, int depth)
    {
        BrushImport out;
        if (lockedZip(data)) {
            out.error = tr("\"%1\" is locked with a password. Protected files are not opened.").arg(name);
            return out;
        }
        QByteArray copy = data;
        QBuffer buffer(&copy);
        buffer.open(QIODevice::ReadOnly);
        io::ZipReader zip;
        QString why;
        if (!zip.openBounded(&buffer, &why)) {
            out.error = why;
            return out;
        }
        qint64 unpacked = 0;
        auto read = [&](const QString &entry) {
            QByteArray bytes;
            QString error;
            if (unpacked < brushimport::kMaxUnpacked
                && zip.readBounded(entry, &bytes, brushimport::kMaxEntry, &error))
                unpacked += bytes.size();
            else if (!error.isEmpty())
                out.note(error);
            return bytes;
        };
        QStringList names = zip.names();
        names.sort();

        // Archived brushes: a folder holding Brush.archive, or the file itself.
        QHash<QString, QString> folders; // Folder (with '/') -> archive entry
        QStringList order;
        for (const QString &entry : std::as_const(names)) {
            const qsizetype slash = entry.lastIndexOf(QLatin1Char('/'));
            if (entry.mid(slash + 1).compare(QLatin1String("Brush.archive"), Qt::CaseInsensitive) != 0)
                continue;
            const QString folder = entry.left(slash + 1);
            folders.insert(folder, entry);
            order.push_back(folder);
        }
        if (!order.isEmpty()) {
            QString set = stem(name);
            // The set's list gives its name and the order of its folders.
            if (zip.contains(QStringLiteral("brushset.plist"))) {
                const QVariantMap list = readPlist(read(QStringLiteral("brushset.plist"))).toMap();
                if (!list.value("name").toString().trimmed().isEmpty())
                    set = cleanName(list.value("name").toString());
                QStringList sorted;
                const QVariantList wanted = list.value("brushes").toList();
                for (const QVariant &v : wanted) {
                    const QString folder = v.toString() + QLatin1Char('/');
                    if (folders.contains(folder) && !sorted.contains(folder))
                        sorted.push_back(folder);
                }
                for (const QString &folder : std::as_const(order))
                    if (!sorted.contains(folder))
                        sorted.push_back(folder);
                order = sorted;
            }
            // Folders inside a brush's folder are its second brush or its reset copy.
            QStringList top;
            for (const QString &folder : std::as_const(order)) {
                bool inside = false;
                for (const QString &other : std::as_const(order))
                    inside = inside || (other != folder && folder.startsWith(other));
                const bool reset = folder.endsWith(QLatin1String("Reset/"), Qt::CaseInsensitive);
                if (!inside && !reset)
                    top.push_back(folder);
                else if (!reset)
                    out.note(tr("A second brush painted together with the first has no counterpart."));
            }
            const bool single = lowerSuffix(name) != QLatin1String("brushset") && top.size() == 1;
            for (const QString &folder : std::as_const(top)) {
                if (out.brushes.size() >= brushimport::kMaxBrushes)
                    break;
                auto beside = [&](const char *file) {
                    const QString wanted = folder + QLatin1String(file);
                    for (const QString &entry : std::as_const(names))
                        if (entry.compare(wanted, Qt::CaseInsensitive) == 0)
                            return read(entry);
                    return QByteArray();
                };
                BrushImport one = readArchiveBrush(read(folders.value(folder)), beside("Shape.png"),
                    beside("Grain.png"), single ? stem(name) : tr("Brush %1").arg(out.brushes.size() + 1));
                for (BrushPreset &p : one.brushes)
                    p.group = single ? QString::fromLatin1(brushgroup::Decoration) : set;
                if (!one.error.isEmpty())
                    one.note(one.error);
                out.take(std::move(one));
            }
            if (out.brushes.isEmpty())
                out.error = tr("No brush in \"%1\" could be read.").arg(name);
            return out;
        }

        // Otherwise: every brush file inside. Pictures belong to presets that
        // name them; they are brushes themselves only when nothing else is.
        BrushFiles beside;
        QStringList presets, others, pictures;
        for (const QString &entry : std::as_const(names)) {
            if (entry.endsWith(QLatin1Char('/')) || entry.startsWith(QLatin1String("__MACOSX")))
                continue;
            const QString suffix = lowerSuffix(entry);
            if (suffix == QLatin1String("kpp"))
                presets << entry;
            else if (brushFileSuffixes().contains(suffix))
                others << entry;
            else if (isPicture(suffix))
                pictures << entry;
        }
        for (const QStringList *list : { &others, &pictures })
            for (const QString &entry : *list)
                if (!presets.isEmpty() && beside.size() < brushimport::kMaxBrushes)
                    beside.insert(QFileInfo(entry).fileName().toLower(), read(entry));
        const QString group = stem(name);
        auto collect = [&](BrushImport &&one) {
            for (BrushPreset &p : one.brushes)
                p.group = group;
            if (!one.error.isEmpty())
                one.note(one.error);
            out.take(std::move(one));
        };
        if (!presets.isEmpty()) {
            for (const QString &entry : std::as_const(presets))
                if (out.brushes.size() < brushimport::kMaxBrushes)
                    collect(readKpp(read(entry), stem(entry), beside));
        } else {
            const QStringList &files = others.isEmpty() ? pictures : others;
            for (const QString &entry : files) {
                if (out.brushes.size() >= brushimport::kMaxBrushes || depth > 0)
                    break;
                const QString suffix = lowerSuffix(entry);
                // One level of archives inside an archive, no more.
                const bool nested = suffix == QLatin1String("zip") || suffix == QLatin1String("bundle");
                if (nested)
                    continue;
                BrushImport one;
                if (suffix == QLatin1String("brush") || suffix == QLatin1String("brushset"))
                    one = zipBrushes(read(entry), QFileInfo(entry).fileName(), depth + 1);
                else
                    one = readBrushData(read(entry), QFileInfo(entry).fileName());
                collect(std::move(one));
            }
        }
        if (out.brushes.isEmpty() && out.error.isEmpty())
            out.error = tr("\"%1\" holds no brushes.").arg(name);
        return out;
    }

} // namespace

void BrushImport::take(BrushImport &&other)
{
    const qsizetype room = brushimport::kMaxBrushes - brushes.size();
    brushes += other.brushes.mid(0, std::max<qsizetype>(0, room));
    for (const QString &n : std::as_const(other.notes))
        note(n);
}

QStringList brushFileSuffixes()
{
    return { QStringLiteral("wpbrush"), QStringLiteral("wpbrushset"), QStringLiteral("abr"),
        QStringLiteral("sut"), QStringLiteral("sutg"), QStringLiteral("brush"), QStringLiteral("brushset"),
        QStringLiteral("gbr"), QStringLiteral("gih"), QStringLiteral("kpp"), QStringLiteral("bundle") };
}

bool isBrushFile(const QString &path) { return brushFileSuffixes().contains(lowerSuffix(path)); }

QImage decodeBrushPicture(const QByteArray &data)
{
    if (data.isEmpty())
        return {};
    QByteArray copy = data;
    QBuffer buffer(&copy);
    buffer.open(QIODevice::ReadOnly);
    QImageReader reader(&buffer);
    const QSize size = reader.size();
    if (!size.isValid() || size.width() > 16384 || size.height() > 16384
        || qint64(size.width()) * size.height() > 64LL * 1024 * 1024)
        return {};
    QImage img = reader.read();
    if (img.isNull())
        return {};
    if (img.width() > 1024 || img.height() > 1024)
        img = img.scaled(1024, 1024, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    return img.convertToFormat(QImage::Format_Grayscale8);
}

BrushImport readBrushData(const QByteArray &data, const QString &name)
{
    const QString suffix = lowerSuffix(name);
    if (suffix == QLatin1String("wpbrush") || suffix == QLatin1String("wpbrushset"))
        return ownBrushes(data, name);
    if (suffix == QLatin1String("abr"))
        return abrBrushes(data, name);
    if (suffix == QLatin1String("sut") || suffix == QLatin1String("sutg"))
        return sutBrushes(data, name);
    if (suffix == QLatin1String("brush") || suffix == QLatin1String("brushset")
        || suffix == QLatin1String("bundle") || suffix == QLatin1String("zip"))
        return zipBrushes(data, name, 0);
    if (suffix == QLatin1String("gbr"))
        return readGbr(data, stem(name));
    if (suffix == QLatin1String("gih"))
        return readGih(data, stem(name));
    if (suffix == QLatin1String("kpp"))
        return readKpp(data, stem(name));
    QByteArray copy = data;
    QBuffer buffer(&copy);
    buffer.open(QIODevice::ReadOnly);
    if (QImageReader(&buffer).canRead())
        return pictureBrush(data, name);
    BrushImport out;
    out.error = tr("Unsupported brush file: %1").arg(QFileInfo(name).fileName());
    return out;
}

BrushImport importBrushes(const QString &path)
{
    BrushImport out;
    const QFileInfo info(path);
    QFile f(path);
    // Regular files only: a pipe or a device would never end.
    if (!info.isFile() || !f.open(QIODevice::ReadOnly)) {
        out.error = tr("Cannot open %1.").arg(info.fileName());
        return out;
    }
    const QByteArray data = f.read(brushimport::kMaxFile + 1);
    if (data.size() > brushimport::kMaxFile) {
        out.error = tr("%1 is too large to import.").arg(info.fileName());
        return out;
    }
    return readBrushData(data, info.fileName());
}

QByteArray writeBrushSet(const QVector<BrushPreset> &brushes, const QString &name)
{
    QJsonArray all;
    for (const BrushPreset &p : brushes)
        all.append(p.toJson());
    const QJsonObject o { { "format", "widerpro-brush-set" }, { "name", name }, { "brushes", all } };
    return QJsonDocument(o).toJson(QJsonDocument::Compact);
}

} // namespace wp
