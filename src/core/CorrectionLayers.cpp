#include "core/CorrectionLayers.h"

#include <QCoreApplication>

#include <algorithm>

namespace wp::corrections {

QString noteText(const Layer &layer)
{
    if (!layer.correction)
        return {};
    const CorrectionInfo &c = *layer.correction;
    QString s = c.roleLabel();
    if (!c.author.isEmpty())
        s += QStringLiteral(" (%1)").arg(c.author);
    if (c.date.isValid())
        s += QLatin1Char(' ') + c.date.toString(Qt::ISODate);
    return s + QStringLiteral(": ") + layer.name;
}

Layer *create(Document &doc, const CorrectionInfo &info, const QString &name)
{
    const QString text
        = QCoreApplication::translate("wp::corrections", "New Correction Layer");
    QString base = name;
    if (base.isEmpty())
        base = info.author.isEmpty()
            ? QCoreApplication::translate("wp::corrections", "Correction")
            : QCoreApplication::translate("wp::corrections", "Correction %1").arg(info.author);
    auto layer = std::make_unique<Layer>(LayerType::Drawing, doc.scene().uniqueLayerName(base));
    layer->uid = newUid();
    layer->correction = info;
    layer->tagColor = info.color;

    Uid parent = doc.scene().root->uid;
    int index = 0;
    if (const Layer *cur = doc.currentLayer(); cur && cur->parent) {
        parent = cur->parent->uid;
        index = cur->indexInParent();
    }
    const int frame = doc.currentFrame();
    doc.beginMacro(text);
    Layer *created = doc.insertLayer(std::move(layer), parent, index, text);
    const QString note = noteText(*created);
    doc.modifyTimesheet(text, [frame, note](Timesheet &t) {
        QString &m = t.memos[frame];
        m = m.isEmpty() ? note : m + QStringLiteral("; ") + note;
    });
    doc.endMacro();
    return created;
}

QStringList authors(const Scene &scene)
{
    QStringList out;
    scene.forEachLayer([&out](Layer *l) {
        if (l->correction && !out.contains(l->correction->author))
            out << l->correction->author;
    });
    out.sort(Qt::CaseInsensitive);
    return out;
}

QVector<Uid> layers(const Scene &scene)
{
    QVector<Uid> out;
    for (const Layer *l : scene.layersInOrder())
        if (l->correction)
            out.push_back(l->uid);
    return out;
}

namespace {
int apply(Document &doc, const QString &text, const std::function<std::optional<bool>(const Layer &)> &want)
{
    QVector<std::pair<Uid, bool>> todo;
    for (const Layer *l : doc.scene().layersInOrder()) {
        if (!l->correction)
            continue;
        const std::optional<bool> v = want(*l);
        if (v && l->visible != *v)
            todo.push_back({ l->uid, *v });
    }
    if (todo.isEmpty())
        return 0;
    doc.beginMacro(text);
    for (const auto &t : todo)
        doc.modifyLayer(t.first, text, [v = t.second](Layer &l) { l.visible = v; });
    doc.endMacro();
    return int(todo.size());
}
} // namespace

int setVisible(Document &doc, bool visible, const QString &author)
{
    const QString text = visible ? QCoreApplication::translate("wp::corrections", "Show Corrections")
                                 : QCoreApplication::translate("wp::corrections", "Hide Corrections");
    return apply(doc, text, [&](const Layer &l) -> std::optional<bool> {
        if (!author.isEmpty() && l.correction->author != author)
            return std::nullopt;
        return visible;
    });
}

int showOnlyAuthor(Document &doc, const QString &author)
{
    return apply(doc, QCoreApplication::translate("wp::corrections", "Filter Corrections by Author"),
        [&](const Layer &l) -> std::optional<bool> { return l.correction->author == author; });
}

QStringList noteLines(const Scene &scene)
{
    QStringList out;
    for (const Layer *l : scene.layersInOrder())
        if (l->correction)
            out << noteText(*l);
    return out;
}

} // namespace wp::corrections
