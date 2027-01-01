#include "app/LayerSets.h"

#include "app/LayerOps.h"
#include "render/Renderer.h"

#include <QCoreApplication>
#include <QDir>
#include <QHash>
#include <QRegularExpression>

#include <algorithm>

namespace wp::layersets {

namespace {

    QString tr(const char *text) { return QCoreApplication::translate("wp::LayerSets", text); }

    void apply(Layer &l, const LayerSet::Entry &entry)
    {
        l.visible = entry.visible;
        AnimatedValue &opacity = l.transform.channel(Channel::Opacity);
        if (opacity.keys().isEmpty())
            opacity.setBaseValue(entry.opacity);
        else if (opacity.keys().size() == 1)
            opacity.setKey(opacity.keys().firstKey(), entry.opacity);
        // A fade over several keys belongs to the animation, not to the set.
    }

    bool sameOpacity(const Layer &l, const LayerSet::Entry &entry)
    {
        return l.transform.channel(Channel::Opacity).keys().size() > 1
            || qAbs(l.transform.opacityAt(0) * 100.0 - entry.opacity) < 0.01;
    }

    bool valid(const Document &doc, int index)
    {
        return index >= 0 && index < doc.scene().layerSets.size();
    }

} // namespace

LayerSet capture(const Document &doc, const QString &name)
{
    LayerSet set;
    set.name = name;
    for (const Layer *l : doc.scene().layersInOrder()) {
        if (!l->selectionStore)
            set.entries.push_back(
                { l->uid, l->visible, l->transform.opacityAt(doc.currentFrame()) * 100.0 });
    }
    return set;
}

QString nextName(const Document &doc)
{
    for (int i = 1;; ++i) {
        const QString name = tr("Set %1").arg(i);
        const auto &sets = doc.scene().layerSets;
        if (std::none_of(sets.begin(), sets.end(),
                [&name](const LayerSet &s) { return s.name == name; }))
            return name;
    }
}

void save(Document &doc, const QString &name)
{
    const LayerSet set = capture(doc, name.trimmed().isEmpty() ? nextName(doc) : name.trimmed());
    doc.modifyLayerSets(
        tr("Save Layer Set"), [&set](QVector<LayerSet> &sets) { sets.push_back(set); });
}

void update(Document &doc, int index)
{
    if (!valid(doc, index))
        return;
    const LayerSet set = capture(doc, doc.scene().layerSets[index].name);
    doc.modifyLayerSets(
        tr("Update Layer Set"), [&set, index](QVector<LayerSet> &sets) { sets[index] = set; });
}

void rename(Document &doc, int index, const QString &name)
{
    if (valid(doc, index) && !name.trimmed().isEmpty())
        doc.modifyLayerSets(tr("Rename Layer Set"), [&](QVector<LayerSet> &sets) {
            sets[index].name = name.trimmed();
        });
}

void remove(Document &doc, int index)
{
    if (valid(doc, index))
        doc.modifyLayerSets(
            tr("Delete Layer Set"), [index](QVector<LayerSet> &sets) { sets.removeAt(index); });
}

void show(Document &doc, int index)
{
    if (!valid(doc, index))
        return;
    QHash<Uid, LayerSet::Entry> entries;
    for (const LayerSet::Entry &e : doc.scene().layerSets[index].entries)
        entries.insert(e.uid, e);
    QVector<Uid> uids;
    for (const Layer *l : doc.scene().layersInOrder()) {
        const auto it = entries.constFind(l->uid);
        if (it == entries.constEnd())
            continue;
        if (l->visible != it->visible || !sameOpacity(*l, *it))
            uids.push_back(l->uid);
    }
    layerops::modifyDragged(doc, uids, tr("Show Layer Set"),
        [&entries](Layer &l) { apply(l, entries.value(l.uid)); }, layerops::newDragSerial());
}

bool isShown(const Document &doc, int index)
{
    if (!valid(doc, index))
        return false;
    for (const LayerSet::Entry &e : doc.scene().layerSets[index].entries) {
        const Layer *l = doc.layer(e.uid);
        if (!l)
            continue;
        if (l->visible != e.visible || !sameOpacity(*l, e))
            return false;
    }
    return true;
}

QStringList exportPictures(const Document &doc, const QString &folder, QString *error)
{
    auto fail = [error](const QString &message) {
        if (error)
            *error = message;
        return QStringList();
    };
    if (doc.scene().layerSets.isEmpty())
        return fail(tr("There are no layer sets yet."));
    if (!QDir().mkpath(folder))
        return fail(tr("The folder could not be made."));
    static const QRegularExpression unsafe(QStringLiteral("[\\\\/:*?\"<>|\\x00-\\x1f]"));
    auto safe = [](QString name) { return name.replace(unsafe, QStringLiteral("_")); };
    QStringList written;
    for (const LayerSet &set : doc.scene().layerSets) {
        const auto scene = doc.scene().snapshotForFrame(doc.currentFrame());
        for (const LayerSet::Entry &e : set.entries) {
            if (Layer *l = scene->findLayer(e.uid))
                apply(*l, e);
        }
        QString base = safe(doc.scene().name.isEmpty() ? tr("scene") : doc.scene().name)
            + QLatin1Char('_') + safe(set.name);
        QString path = QDir(folder).filePath(base + QStringLiteral(".png"));
        for (int i = 2; written.contains(path, Qt::CaseInsensitive); ++i)
            path = QDir(folder).filePath(QStringLiteral("%1_%2.png").arg(base).arg(i));
        if (!Renderer::renderFrame(*scene, doc.currentFrame()).save(path, "PNG"))
            return fail(tr("\"%1\" could not be written.").arg(path));
        written.push_back(path);
    }
    return written;
}

} // namespace wp::layersets
