#include "agent/PageOps.h"

#include "canvas/CanvasView.h"
#include "core/Document.h"
#include "core/Pages.h"
#include "core/Scene.h"

namespace wp::agent {

namespace {

    constexpr int kMostPages = 2000;

    Reply done(Document &doc)
    {
        const Scene &s = doc.scene();
        return { QStringLiteral("ok pg %1/%2 \"%3\" %4x%5")
                     .arg(doc.currentPage() + 1)
                     .arg(doc.pages().size())
                     .arg(s.timelineName)
                     .arg(s.width)
                     .arg(s.height) };
    }

} // namespace

bool isPageOperation(const QString &verb)
{
    return verb == QLatin1String("pg") || verb == QLatin1String("pg+") || verb == QLatin1String("pg-");
}

Reply pageOperation(const AppContext &ctx, const QString &line)
{
    Document &doc = *ctx.doc;
    const QString text = line.simplified();
    const QString op = text.section(QLatin1Char(' '), 0, 0);
    const QString rest = text.section(QLatin1Char(' '), 1);
    const QString word = rest.section(QLatin1Char(' '), 0, 0);
    const QString value = rest.section(QLatin1Char(' '), 1);
    const auto bad = [](const QString &why) { return Reply { why, true }; };
    const auto usage = [&] {
        return bad(QStringLiteral("pg N | pg+ [NAME] | pg- | pg height PX | pg name TEXT | pg notes TEXT"));
    };
    if (op == QLatin1String("pg+")) {
        if (doc.pages().size() >= kMostPages)
            return bad(QStringLiteral("%1 pages are the most").arg(kMostPages));
        if (rest.size() > 80 || (!rest.isEmpty() && doc.pages().contains(rest)))
            return bad(QStringLiteral("a new name of up to 80 letters, not used yet"));
        doc.beginMacro(QObject::tr("MCP edit"));
        const bool added = doc.addPage(doc.currentPage());
        if (added && !rest.isEmpty())
            doc.renamePage(doc.currentPage(), rest);
        doc.endMacro();
        return added ? done(doc) : bad(QStringLiteral("the page could not be added"));
    }
    if (op == QLatin1String("pg-")) {
        if (!rest.isEmpty())
            return usage();
        if (!doc.removePage(doc.currentPage()))
            return bad(QStringLiteral("the only page cannot be removed"));
        return done(doc);
    }
    bool ok = false;
    if (const int n = word.toInt(&ok); ok && value.isEmpty()) {
        if (n < 1 || n > doc.pages().size())
            return bad(QStringLiteral("pages are 1..%1").arg(doc.pages().size()));
        if (ctx.canvas)
            ctx.canvas->showPage(n - 1); // The person watches along
        else
            doc.goToPage(n - 1);
        return done(doc);
    }
    if (word == QLatin1String("height")) {
        const int h = value.toInt(&ok);
        if (!ok || h < 16 || h > 16384)
            return bad(QStringLiteral("pg height 16..16384"));
        doc.setPageHeight(h);
        return done(doc);
    }
    if (word == QLatin1String("name")) {
        if (value.isEmpty() || value.size() > 80
            || (value != doc.scene().timelineName && !doc.renamePage(doc.currentPage(), value)))
            return bad(QStringLiteral("a new name of up to 80 letters, not used yet"));
        return done(doc);
    }
    if (word == QLatin1String("notes")) {
        if (value.size() > 20000)
            return bad(QStringLiteral("notes: 20000 letters at most"));
        QString notes = value;
        doc.setPageNotes(notes.replace(QLatin1String("\\n"), QLatin1String("\n")));
        return done(doc);
    }
    return usage();
}

Reply listPages(Document &doc, int offset)
{
    const QStringList names = doc.pages();
    if (offset < 0 || offset > names.size())
        return { QStringLiteral("offset 0..%1").arg(names.size()), true };
    QStringList rows { QStringLiteral("%1 %2 pages").arg(projectKindId(doc.scene().kind)).arg(names.size()) };
    for (int i = offset; i < names.size() && i < offset + 40; ++i) {
        const Scene *s = pages::find(doc.scene(), names[i]);
        QString row = QStringLiteral("%1%2 \"%3\" %4x%5")
                          .arg(i + 1)
                          .arg(i == doc.currentPage() ? QStringLiteral("*") : QString())
                          .arg(names[i])
                          .arg(s->width)
                          .arg(s->height);
        if (!s->pageNotes.isEmpty())
            row += QStringLiteral(" notes: ") + s->pageNotes.simplified().left(48);
        rows << row;
    }
    if (offset + 40 < names.size())
        rows << QStringLiteral("more @%1").arg(offset + 40);
    return { rows.join(QLatin1Char('\n')) };
}

} // namespace wp::agent
