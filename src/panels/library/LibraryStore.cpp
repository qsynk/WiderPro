#include "panels/library/LibraryStore.h"

#include "core/Document.h"
#include "core/Symbols.h"
#include "io/ProjectIO.h"
#include "panels/library/BuiltinSymbols.h"
#include "panels/library/LibraryOps.h"
#include "panels/library/Materials.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QMimeData>
#include <QSet>
#include <QSettings>
#include <QUrl>

#include <algorithm>

namespace wp::library {

namespace {

    QString tr(const char *s)
    {
        return QCoreApplication::translate("wp::Library", s);
    }

    constexpr const char *kFavourites = "library/favourites";

    bool isSymbolFile(const QString &path)
    {
        return path.endsWith(QLatin1Char('.') + QLatin1String(kSymbolExtension), Qt::CaseInsensitive);
    }

    Layer *putScene(Document &doc, std::unique_ptr<Scene> pack, const QPointF *stage, QString *error)
    {
        if (!pack || !pack->symbol) {
            if (error && error->isEmpty())
                *error = tr("This is not a symbol.");
            return nullptr;
        }
        doc.beginMacro(tr("Place Symbol"));
        const Uid id = symbols::bring(doc, *pack);
        // One from elsewhere has no place of its own here: the middle of the picture.
        const QPointF middle = doc.scene().cameraMatrixAt(doc.currentFrame()).map(QPointF());
        Layer *made = id ? symbols::place(doc, id, stage ? stage : &middle, error) : nullptr;
        doc.endMacro();
        return made;
    }

} // namespace

QString Entry::key() const
{
    switch (kind) {
    case Kind::Symbol:
        return QStringLiteral("symbol:%1").arg(symbol, 0, 16);
    case Kind::Builtin:
        return QStringLiteral("builtin:") + builtin;
    default:
        return QStringLiteral("file:") + path;
    }
}

bool isFavourite(const QString &key)
{
    return QSettings().value(QLatin1String(kFavourites)).toStringList().contains(key);
}

void setFavourite(const QString &key, bool on)
{
    QSettings settings;
    QStringList all = settings.value(QLatin1String(kFavourites)).toStringList();
    all.removeAll(key);
    if (on)
        all << key;
    settings.setValue(QLatin1String(kFavourites), all);
}

QString builtinFolder()
{
    return QStringLiteral(":builtin");
}

QVector<Entry> projectEntries(const Scene &scene, const QString &folder)
{
    QVector<Entry> out;
    QStringList folders;
    const QVector<const Scene *> all = symbols::all(scene);
    if (folder.isEmpty())
        for (const Scene *s : all)
            if (!s->symbolFolder.isEmpty() && !folders.contains(s->symbolFolder))
                folders << s->symbolFolder;
    folders.sort(Qt::CaseInsensitive);
    for (const QString &f : std::as_const(folders))
        out << Entry { Entry::Kind::Folder, f, f, 0, {}, 0 };
    for (const Scene *s : all)
        if (s->symbolFolder == folder)
            out << Entry { Entry::Kind::Symbol, s->timelineName, folder, s->symbolId, {},
                symbols::uses(scene, s->symbolId) };
    return out;
}

QVector<Entry> computerEntries(const QString &root, const QString &dir)
{
    QVector<Entry> out;
    if (dir == builtinFolder()) {
        for (const QString &id : builtinsymbols::ids())
            out << Entry { Entry::Kind::Builtin, builtinsymbols::title(id), {}, 0, id, 0 };
        return out;
    }
    if (dir == root)
        out << Entry { Entry::Kind::Folder, tr("Built in"), builtinFolder(), 0, {}, 0 };
    const QDir d(dir);
    for (const QFileInfo &fi : d.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name | QDir::IgnoreCase))
        out << Entry { Entry::Kind::Folder, fi.fileName(), fi.absoluteFilePath(), 0, {}, 0 };
    for (const QFileInfo &fi : d.entryInfoList(QDir::Files, QDir::Name | QDir::IgnoreCase)) {
        const auto kind = kindOfFile(fi.fileName());
        // The picture of a layer template is not a material of its own.
        if (!kind
            || (*kind == Entry::Kind::Picture
                && QFileInfo::exists(d.filePath(fi.completeBaseName() + QLatin1Char('.')
                    + QLatin1String(io::kTemplateExtension)))))
            continue;
        out << Entry { *kind, fi.completeBaseName(), fi.absoluteFilePath(), 0, {}, 0 };
    }
    return out;
}

std::unique_ptr<Scene> load(const Scene &scene, const Entry &entry)
{
    switch (entry.kind) {
    case Entry::Kind::Symbol:
        return symbols::package(scene, entry.symbol);
    case Entry::Kind::Builtin:
        return builtinsymbols::make(entry.builtin);
    case Entry::Kind::SymbolFile:
        return io::loadScene(entry.path);
    default:
        return nullptr;
    }
}

Layer *put(Document &doc, const Entry &entry, const QPointF *stage, QString *error)
{
    switch (entry.kind) {
    case Entry::Kind::Symbol:
        return symbols::place(doc, entry.symbol, stage, error);
    case Entry::Kind::Builtin:
        return putScene(doc, builtinsymbols::make(entry.builtin), stage, error);
    case Entry::Kind::SymbolFile:
        return putScene(doc, io::loadScene(entry.path, error), stage, error);
    case Entry::Kind::TemplateFile:
        return insertTemplate(&doc, entry.path, error);
    case Entry::Kind::Folder:
    case Entry::Kind::Model: // Comes in through the window (SpaceInsert)
        return nullptr;
    default: {
        Layer *made = nullptr;
        use(doc, entry, stage, error, &made);
        return made;
    }
    }
}

QString keep(const Scene &scene, Uid symbol, const QString &dir, QString *error)
{
    const std::unique_ptr<Scene> pack = symbols::package(scene, symbol);
    if (!pack)
        return {};
    QString name = sanitizedFileName(pack->timelineName);
    if (name.isEmpty())
        name = tr("Symbol");
    QDir().mkpath(dir);
    const auto file = [&](int n) {
        return QDir(dir).filePath((n > 1 ? QStringLiteral("%1 %2").arg(name).arg(n) : name)
            + QLatin1Char('.') + QLatin1String(kSymbolExtension));
    };
    int n = 1;
    while (QFileInfo::exists(file(n)))
        ++n;
    return io::saveScene(*pack, file(n), error) ? file(n) : QString();
}

QMimeData *dragData(const Scene &scene, const Entry &entry)
{
    auto *mime = new QMimeData;
    // Files travel as files: the canvas knows pictures, brushes and models.
    if (entry.kind != Entry::Kind::Folder && entry.kind != Entry::Kind::Symbol
        && entry.kind != Entry::Kind::Builtin)
        mime->setUrls({ QUrl::fromLocalFile(entry.path) });
    if (entry.kind == Entry::Kind::Symbol || entry.kind == Entry::Kind::SymbolFile
        || entry.kind == Entry::Kind::Builtin) {
        if (const std::unique_ptr<Scene> pack = load(scene, entry))
            mime->setData(QLatin1String(kSymbolMime),
                QJsonDocument(io::sceneToJson(*pack)).toJson(QJsonDocument::Compact));
    }
    return mime;
}

bool takesDrag(const QMimeData *mime)
{
    if (mime->hasFormat(QLatin1String(kSymbolMime)))
        return true;
    for (const QUrl &url : mime->urls())
        if (url.isLocalFile())
            if (const auto kind = kindOfFile(url.toLocalFile()))
                if (*kind == Entry::Kind::SymbolFile || *kind == Entry::Kind::TemplateFile
                    || *kind == Entry::Kind::Palette || *kind == Entry::Kind::Tone || *kind == Entry::Kind::Look)
                    return true;
    return false;
}

Layer *drop(Document &doc, const QMimeData *mime, const QPointF &stage, QString *error)
{
    if (mime->hasFormat(QLatin1String(kSymbolMime))) {
        const QJsonDocument json = QJsonDocument::fromJson(mime->data(QLatin1String(kSymbolMime)));
        return putScene(doc, io::sceneFromJson(json.object(), error), &stage, error);
    }
    for (const QUrl &url : mime->urls()) {
        const QString path = url.toLocalFile();
        const auto kind = kindOfFile(path);
        if (!kind)
            continue;
        Entry entry;
        entry.kind = *kind;
        entry.path = path;
        return put(doc, entry, &stage, error);
    }
    return nullptr;
}

} // namespace wp::library
