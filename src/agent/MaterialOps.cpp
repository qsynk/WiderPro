#include "agent/MaterialOps.h"

#include "agent/Ids.h"
#include "agent/Output.h"
#include "app/space/SpaceInsert.h"
#include "core/Document.h"
#include "core/Scene.h"
#include "panels/library/LibraryOps.h"
#include "panels/library/Materials.h"

#include <QDir>
#include <QFileInfo>

namespace wp::agent {

namespace {

    Reply bad(const QString &text) { return { text, true }; }

    // A path inside `root`, or empty when it would leave it.
    QString inside(const QString &root, const QString &name)
    {
        const QString clean = QDir::cleanPath(name);
        if (clean.isEmpty() || clean == QLatin1String(".") || QDir::isAbsolutePath(clean)
            || clean == QLatin1String("..") || clean.startsWith(QLatin1String("../")))
            return {};
        return QDir(root).filePath(clean);
    }

} // namespace

std::optional<Reply> materialOperation(const AppContext &ctx, const QString &line, double grid)
{
    QStringList w = line.simplified().split(QLatin1Char(' '));
    if (w.takeFirst() != QLatin1String("material"))
        return {};
    const Reply usage = bad(QStringLiteral(
        "material list [FOLDER] [find=TEXT] | use NAME [X Y] | tag NAME [WORD...] | favourite NAME on|off | "
        "keep palette|brush|tone|look [FOLDER] | import FOLDER | export FILE.wpmat [FOLDER]. "
        "A name with spaces goes in quotes"));
    // Words, quoted ones kept whole.
    QStringList words;
    const QString rest = line.simplified().mid(9);
    QString word;
    bool quoted = false;
    for (const QChar c : rest) {
        if (c == QLatin1Char('"'))
            quoted = !quoted;
        else if (c == QLatin1Char(' ') && !quoted) {
            if (!word.isEmpty())
                words << word;
            word.clear();
        } else
            word += c;
    }
    if (!word.isEmpty())
        words << word;
    if (words.isEmpty())
        return usage;
    const QString what = words.takeFirst();
    const QString root = library::ensureLibraryFolder();
    const auto folder = [&](const QString &name) { return name.isEmpty() ? root : inside(root, name); };
    // A material by its path, with or without the suffix.
    const auto find = [&](const QString &name) -> std::optional<library::Entry> {
        const QString path = inside(root, name);
        if (path.isEmpty())
            return {};
        for (const library::Entry &e : library::allEntries(root, QFileInfo(path).absolutePath()))
            if (QFileInfo(e.path) == QFileInfo(path) || e.path.section(QLatin1Char('.'), 0, -2) == path)
                return e;
        return {};
    };
    const auto relative = [&](const QString &path) { return QDir(root).relativeFilePath(path); };
    const auto quote = [](const QString &s) {
        return s.contains(QLatin1Char(' ')) ? QLatin1Char('"') + s + QLatin1Char('"') : s;
    };

    if (what == QLatin1String("list")) {
        QString text, name;
        for (const QString &v : std::as_const(words))
            if (v.startsWith(QLatin1String("find=")))
                text = v.mid(5);
            else
                name = v;
        const QString dir = folder(name);
        if (dir.isEmpty() || !QFileInfo(dir).isDir())
            return bad(QStringLiteral("no folder \"%1\"").arg(name.left(60)));
        QStringList rows;
        for (const library::Entry &e : library::allEntries(root, dir)) {
            if (!library::matches(root, e, text))
                continue;
            QString row = QStringLiteral("%1 %2").arg(library::groupOf(e.kind), quote(relative(e.path)));
            if (const QStringList tags = library::tags(root, e.path); !tags.isEmpty())
                row += QStringLiteral(" #") + tags.join(QStringLiteral(" #"));
            if (library::isFavourite(e.key()))
                row += QStringLiteral(" favourite");
            rows << row;
            if (rows.size() >= 200)
                break;
        }
        return Reply { rows.isEmpty() ? QStringLiteral("none") : rows.join(QLatin1Char('\n')), false };
    }
    if (what == QLatin1String("use") && (words.size() == 1 || words.size() == 3)) {
        const auto entry = find(words[0]);
        if (!entry)
            return bad(QStringLiteral("no material \"%1\". material list names them").arg(words[0].left(60)));
        std::optional<QPointF> at;
        if (words.size() == 3) {
            bool a = false, b = false;
            const Scene &s = ctx.doc->scene();
            const QPointF page(words[1].toDouble(&a), words[2].toDouble(&b));
            if (!a || !b || std::abs(page.x()) > 1e6 || std::abs(page.y()) > 1e6)
                return usage;
            at = QPointF(page.x() * s.width / grid - s.width / 2.0, page.y() * s.height / grid - s.height / 2.0);
        }
        if (entry->kind == library::Entry::Kind::Model) {
            if (!ctx.window)
                return bad(QStringLiteral("3D objects need the window"));
            space::importModels(ctx, { entry->path });
            return Reply { QStringLiteral("ok the model is being read"), false };
        }
        const Uid before = ctx.doc->currentLayerUid();
        QString why;
        Layer *made = library::put(*ctx.doc, *entry, at ? &*at : nullptr, &why);
        if (!why.isEmpty())
            return bad(why);
        const Uid uid = made ? made->uid : ctx.doc->currentLayerUid();
        return Reply { uid != before ? QStringLiteral("ok ") + ids::layer(*ctx.doc, uid) : QStringLiteral("ok"), false };
    }
    if (what == QLatin1String("tag") && !words.isEmpty()) {
        const auto entry = find(words.takeFirst());
        if (!entry)
            return bad(QStringLiteral("no such material"));
        library::setTags(root, entry->path, words);
        return Reply { QStringLiteral("ok"), false };
    }
    if (what == QLatin1String("favourite") && words.size() == 2
        && (words[1] == QLatin1String("on") || words[1] == QLatin1String("off"))) {
        const auto entry = find(words[0]);
        if (!entry)
            return bad(QStringLiteral("no such material"));
        library::setFavourite(entry->key(), words[1] == QLatin1String("on"));
        return Reply { QStringLiteral("ok"), false };
    }
    if (what == QLatin1String("keep") && (words.size() == 1 || words.size() == 2)) {
        const QString dir = folder(words.value(1));
        if (dir.isEmpty())
            return usage;
        QString why;
        const QString file = library::keepMaterial(*ctx.doc, words[0], dir, &why);
        return file.isEmpty() ? bad(why) : Reply { QStringLiteral("ok ") + quote(relative(file)), false };
    }
    // Outside the library only the folder for connected apps is read or written.
    const QString own = filesFolder();
    if ((what == QLatin1String("import") && words.size() == 1)
        || (what == QLatin1String("export") && (words.size() == 1 || words.size() == 2))) {
        if (own.isEmpty())
            return bad(QStringLiteral("the user does not allow files"));
        const QString file = inside(own, words[0]);
        if (file.isEmpty())
            return bad(QStringLiteral("a name inside the files folder"));
        QString why;
        if (what == QLatin1String("import")) {
            const int n = QFileInfo(file).isDir() ? library::importFolder(file, root)
                : file.endsWith(QLatin1String(".wpmat"), Qt::CaseInsensitive)
                ? library::importPack(root, file, root, &why)
                : 0;
            return n ? Reply { QStringLiteral("ok %1 materials").arg(n), false }
                     : bad(why.isEmpty() ? QStringLiteral("nothing to import there") : why);
        }
        const QString dir = folder(words.value(1));
        if (dir.isEmpty() || !file.endsWith(QLatin1String(".wpmat"), Qt::CaseInsensitive) || QFileInfo::exists(file))
            return bad(QStringLiteral("export NEW.wpmat [FOLDER]"));
        const int n = library::exportPack(root, dir, file, &why);
        return n ? Reply { QStringLiteral("ok %1 materials").arg(n), false } : bad(why);
    }
    return usage;
}

} // namespace wp::agent
