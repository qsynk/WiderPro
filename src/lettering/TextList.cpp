#include "lettering/TextList.h"

#include "core/Document.h"
#include "core/Pages.h"
#include "core/Scene.h"
#include "lettering/Lettering.h"

#include <QCoreApplication>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <algorithm>
#include <cmath>

namespace wp::lettering {

namespace {

    const ArtContent *artOf(const Drawing &d, int art, Uid sub)
    {
        if (!sub)
            return &d.art[size_t(art)];
        const auto found = d.subArt.find(sub);
        return found == d.subArt.end() ? nullptr : &found->second;
    }

    void collect(const Scene &scene, int page, const QString &name, QVector<Line> &out)
    {
        QVector<Line> found;
        for (const Layer *l : scene.layersInOrder()) {
            if (!l->isDrawingLayer())
                continue;
            for (const auto &[drawing, d] : l->drawings) {
                const int frame = std::max(0, int(l->exposure.indexOf(drawing)));
                const QTransform world = l->worldTransform(frame);
                const auto take = [&, drawing = drawing](const ArtContent &a, int art, Uid sub) {
                    const auto all = words(a);
                    for (const Words &w : all) {
                        Line line;
                        line.page = page;
                        line.pageName = name;
                        line.layer = l->uid;
                        line.drawing = drawing;
                        line.art = art;
                        line.subLayer = sub;
                        line.frame = frame;
                        line.item = w.id;
                        line.fill = w.fill;
                        line.kind = QStringLiteral("text");
                        if (w.balloon)
                            if (const auto b = balloonOf(a, w.id))
                                line.kind = shapeId(b->shape);
                        line.text = w.text;
                        line.box = world.mapRect(w.box);
                        found << line;
                    }
                };
                for (int i = 0; i < kArtLayerCount; ++i)
                    take(d.art[size_t(i)], i, 0);
                for (const auto &[sub, content] : d.subArt)
                    take(content, 0, sub);
            }
        }
        // Rows of things about level with each other, read from the left.
        std::stable_sort(found.begin(), found.end(), [](const Line &a, const Line &b) {
            return a.frame != b.frame ? a.frame < b.frame : a.box.center().y() < b.box.center().y();
        });
        for (qsizetype start = 0; start < found.size();) {
            qsizetype end = start + 1;
            const double level = found[start].box.center().y() + found[start].box.height() * 0.4;
            while (end < found.size() && found[end].frame == found[start].frame && found[end].box.center().y() < level)
                ++end;
            std::stable_sort(found.begin() + start, found.begin() + end,
                [](const Line &a, const Line &b) { return a.box.center().x() < b.box.center().x(); });
            start = end;
        }
        out += found;
    }

    QString field(QString text)
    {
        text.replace(QLatin1Char('"'), QLatin1String("\"\""));
        return QLatin1Char('"') + text + QLatin1Char('"');
    }

    QVector<QStringList> readCsv(const QString &text)
    {
        // Tables may come back with semicolons or tabs between the fields.
        const QString head = text.section(QLatin1Char('\n'), 0, 0);
        const QChar between = head.contains(QLatin1Char('\t')) ? QLatin1Char('\t')
            : head.contains(QLatin1Char(';')) && !head.contains(QLatin1Char(',')) ? QLatin1Char(';')
                                                                                   : QLatin1Char(',');
        QVector<QStringList> rows;
        QStringList row;
        QString value;
        bool quoted = false;
        for (qsizetype i = 0; i < text.size(); ++i) {
            const QChar c = text[i];
            if (quoted) {
                if (c != QLatin1Char('"'))
                    value += c;
                else if (i + 1 < text.size() && text[i + 1] == QLatin1Char('"'))
                    value += text[++i];
                else
                    quoted = false;
            } else if (c == QLatin1Char('"') && value.isEmpty()) {
                quoted = true;
            } else if (c == between) {
                row << value;
                value.clear();
            } else if (c == QLatin1Char('\n')) {
                row << value;
                value.clear();
                rows << row;
                row.clear();
            } else if (c != QLatin1Char('\r')) {
                value += c;
            }
        }
        if (!value.isEmpty() || !row.isEmpty()) {
            row << value;
            rows << row;
        }
        return rows;
    }

} // namespace

QString Line::key() const
{
    return QString::number(layer, 36) + QLatin1Char('/') + drawing + QLatin1Char('/') + item;
}

QVector<Line> lines(const Document &doc, bool allPages)
{
    QVector<Line> out;
    const QStringList names = doc.pages();
    const int current = doc.currentPage();
    for (int i = 0; i < names.size(); ++i) {
        if (!allPages && i != current)
            continue;
        const Scene *scene = i == current ? &doc.scene() : pages::find(doc.scene(), names[i]);
        if (scene)
            collect(*scene, i, names[i], out);
    }
    return out;
}

Applied apply(Document &doc, const QVector<Change> &changes, const QString &step)
{
    Applied out;
    const QVector<Line> all = lines(doc, true);
    QHash<QString, int> byPlace, byKey;
    for (int i = 0; i < all.size(); ++i) {
        byPlace.insert(all[i].pageName + QLatin1Char('\n') + all[i].key(), i);
        byKey[all[i].key()] = byKey.contains(all[i].key()) ? -1 : i;
    }
    // Page by page, drawing by drawing.
    QHash<int, QVector<QPair<int, QString>>> work;
    for (const Change &c : changes) {
        int at = byPlace.value(c.page + QLatin1Char('\n') + c.key, -1);
        if (at < 0)
            at = byKey.value(c.key, -1); // The page was renamed or not given
        if (at < 0) {
            ++out.unknown;
            continue;
        }
        if (all[at].text != c.text)
            work[all[at].page] << qMakePair(at, c.text.left(4000));
    }
    if (work.isEmpty())
        return out;
    const int home = doc.currentPage();
    const Uid layer = doc.currentLayerUid();
    const int frame = doc.currentFrame();
    doc.beginMacro(step);
    QList<int> order = work.keys();
    std::sort(order.begin(), order.end());
    for (const int page : std::as_const(order)) {
        if (page != doc.currentPage())
            doc.goToPage(page);
        QHash<QString, QVector<QPair<int, QString>>> drawings;
        for (const auto &one : std::as_const(work[page]))
            drawings[QString::number(all[one.first].layer) + QLatin1Char('/') + all[one.first].drawing] << one;
        for (const auto &group : std::as_const(drawings)) {
            const Line &first = all[group.first().first];
            const Layer *l = doc.layer(first.layer);
            const Drawing *was = l ? l->findDrawing(first.drawing) : nullptr;
            if (!was || l->isEffectivelyLocked()) {
                out.unknown += int(group.size());
                continue;
            }
            Drawing d = *was;
            for (const auto &[at, text] : group) {
                const Line &line = all[at];
                if (!artOf(d, line.art, line.subLayer))
                    continue;
                ArtContent &art = line.subLayer ? d.subArt[line.subLayer] : d.art[size_t(line.art)];
                Made made;
                if (setWords(art, line.item, text, &made)) {
                    ++out.changed;
                    for (const QChar c : std::as_const(made.missing))
                        if (!out.missing.contains(c))
                            out.missing += c;
                }
            }
            doc.setDrawing(first.layer, d, step);
        }
    }
    if (doc.currentPage() != home) {
        doc.goToPage(home);
        doc.setCurrentLayer(layer);
        doc.setCurrentFrame(frame);
    }
    doc.endMacro();
    return out;
}

Applied replaceAll(Document &doc, const QString &find, const QString &with, bool allPages)
{
    QVector<Change> changes;
    if (!find.isEmpty()) {
        const auto all = lines(doc, allPages);
        for (const Line &line : all)
            if (line.text.contains(find, Qt::CaseInsensitive)) {
                QString text = line.text;
                changes << Change { line.pageName, line.key(), text.replace(find, with, Qt::CaseInsensitive) };
            }
    }
    return apply(doc, changes, QCoreApplication::translate("wp::Lettering", "Replace Words"));
}

QByteArray toCsv(const QVector<Line> &all)
{
    // With a byte order mark, so that spreadsheets read Korean right.
    QString out = QString(QChar(0xFEFF)) + QStringLiteral("page,id,kind,text\r\n");
    for (const Line &line : all)
        out += field(line.pageName) + QLatin1Char(',') + field(line.key()) + QLatin1Char(',') + field(line.kind)
            + QLatin1Char(',') + field(line.text) + QStringLiteral("\r\n");
    return out.toUtf8();
}

QByteArray toJson(const QVector<Line> &all)
{
    QJsonArray texts;
    for (const Line &line : all)
        texts << QJsonObject { { "page", line.pageName }, { "id", line.key() }, { "kind", line.kind },
            { "text", line.text } };
    return QJsonDocument(QJsonObject { { "texts", texts } }).toJson();
}

QVector<Change> readChanges(const QByteArray &data, QString *why)
{
    QVector<Change> out;
    const auto fail = [&](const QString &reason) {
        if (why)
            *why = reason;
        return QVector<Change>();
    };
    QString text = QString::fromUtf8(data);
    if (text.startsWith(QChar(0xFEFF)))
        text.remove(0, 1);
    const QString wrong = QCoreApplication::translate(
        "wp::Lettering", "This is not a table or JSON file with the columns id and text.");
    if (text.trimmed().startsWith(QLatin1Char('{'))) {
        const auto texts = QJsonDocument::fromJson(text.toUtf8()).object().value("texts");
        if (!texts.isArray())
            return fail(wrong);
        const auto all = texts.toArray();
        for (const auto &v : all) {
            const QJsonObject o = v.toObject();
            if (o.value("id").isString() && o.value("text").isString())
                out << Change { o.value("page").toString(), o.value("id").toString(), o.value("text").toString() };
        }
        return out;
    }
    const auto rows = readCsv(text);
    if (rows.isEmpty())
        return fail(wrong);
    QStringList head;
    for (const QString &name : rows.first())
        head << name.trimmed().toLower();
    const int id = int(head.indexOf(QStringLiteral("id"))), words = int(head.indexOf(QStringLiteral("text")));
    const int page = int(head.indexOf(QStringLiteral("page")));
    if (id < 0 || words < 0)
        return fail(wrong);
    for (qsizetype i = 1; i < rows.size(); ++i)
        if (rows[i].size() > std::max(id, words)) {
            QString value = rows[i][words];
            value.replace(QLatin1String("\r\n"), QLatin1String("\n"));
            out << Change { rows[i].value(page), rows[i][id], value };
        }
    return out;
}

} // namespace wp::lettering
