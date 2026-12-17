#include "tools/drawing/TraceLines.h"

#include "app/CommandRegistry.h"

#include <QCheckBox>
#include <QCoreApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QMainWindow>
#include <QMessageBox>
#include <QVBoxLayout>

#include <algorithm>

namespace wp::tracelines {

namespace {

QString nameOf(int i)
{
    switch (i) {
    case 0:
        return QCoreApplication::translate("wp::TraceLines", "Trace Red");
    case 1:
        return QCoreApplication::translate("wp::TraceLines", "Trace Blue");
    default:
        return QCoreApplication::translate("wp::TraceLines", "Trace Green");
    }
}

ColorId findNamed(const PaletteList &list, const QString &name)
{
    for (const Palette &p : list.palettes)
        for (const Swatch &s : p.swatches)
            if (s.name == name)
                return s.id;
    return 0;
}

bool samePoints(const VectorStroke &a, const VectorStroke &b)
{
    if (a.points.size() != b.points.size())
        return false;
    for (int i = 0; i < a.points.size(); ++i)
        if (a.points[i].pos != b.points[i].pos)
            return false;
    return true;
}

const SubLayerDef *traceDef(const Layer &l)
{
    for (const SubLayerDef &d : l.subLayers)
        if (d.role == SubLayerDef::Role::ColourTrace)
            return &d;
    return nullptr;
}

} // namespace

QColor traceColour(const PaletteList &palettes, int index)
{
    static const QColor defaults[3] = { QColor(0xff, 0x52, 0x52), QColor(0x4f, 0x8c, 0xff),
        QColor(0x3c, 0xcf, 0x7a) };
    index = std::clamp(index, 0, 2);
    if (const ColorId id = findNamed(palettes, nameOf(index)))
        return palettes.colorOf(id);
    return defaults[index];
}

Colours ensureSwatches(Document *doc)
{
    Colours c;
    if (!doc)
        return c;
    auto lookup = [&]() {
        const PaletteList &pl = doc->scene().palettes;
        c.red = findNamed(pl, nameOf(0));
        c.blue = findNamed(pl, nameOf(1));
        c.green = findNamed(pl, nameOf(2));
    };
    lookup();
    if (c.red && c.blue && c.green)
        return c;
    doc->modifyPalettes(
        QCoreApplication::translate("wp::TraceLines", "Add Trace Colours"), [&](PaletteList &pl) {
            if (pl.palettes.isEmpty()) {
                Palette p;
                p.uid = newUid();
                p.name = QCoreApplication::translate("wp::TraceLines", "Palette");
                pl.palettes.push_back(p);
            }
            Palette &first = pl.palettes[0];
            for (int i = 0; i < 3; ++i)
                if (!findNamed(pl, nameOf(i)))
                    first.addSolid(nameOf(i), traceColour(PaletteList(), i));
        });
    lookup();
    return c;
}

Uid ensureSubLayer(Document *doc, Uid layerUid)
{
    Layer *l = doc ? doc->scene().findLayer(layerUid) : nullptr;
    if (!l || !l->isDrawingLayer())
        return 0;
    if (const SubLayerDef *d = traceDef(*l))
        return d->uid;
    return doc->addSubLayer(layerUid, QCoreApplication::translate("wp::TraceLines", "Colour Trace"),
        SubLayerDef::Role::ColourTrace, ArtLayer::Colour, ArtMode::Vector);
}

Uid activateTraceLayer(Document *doc)
{
    Layer *l = doc ? doc->currentLayer() : nullptr;
    if (!l || !l->isDrawingLayer())
        return 0;
    const Uid sub = ensureSubLayer(doc, l->uid);
    if (!sub)
        return 0;
    if (const SubLayerDef *d = l->subLayer(sub); d && !d->visible)
        doc->modifySubLayer(l->uid, sub,
            QCoreApplication::translate("wp::TraceLines", "Show Sub-Layer"),
            [](SubLayerDef &s) { s.visible = true; });
    doc->setCurrentSubLayer(sub);
    return sub;
}

int convertTraceLines(Document *doc, Uid layerUid, const ConvertOptions &options)
{
    Layer *l = doc ? doc->scene().findLayer(layerUid) : nullptr;
    if (!l || !l->isDrawingLayer())
        return 0;
    const SubLayerDef *def = traceDef(*l);
    if (!def)
        return 0;
    const Uid sub = def->uid;
    QStringList names;
    if (options.allDrawings) {
        names = l->drawingNames();
    } else if (Drawing *cur = l->drawingAt(doc->currentFrame())) {
        names << cur->name;
    }
    struct Work {
        QString name;
        Drawing before;
        Drawing after;
        int added = 0;
    };
    QVector<Work> work;
    for (const QString &name : std::as_const(names)) {
        const Drawing *d = l->findDrawing(name);
        if (!d)
            continue;
        auto it = d->subArt.find(sub);
        if (it == d->subArt.end() || it->second.strokes.isEmpty())
            continue;
        Work w;
        w.name = name;
        w.before = *d;
        w.after = *d;
        ArtContent &colour = w.after.layer(ArtLayer::Colour);
        for (const VectorStroke &s : std::as_const(it->second.strokes)) {
            if (!s.isValid())
                continue;
            VectorStroke b = s;
            b.uid = newUid();
            b.type = StrokeType::Invisible;
            b.width = 0;
            b.minWidth = 0;
            bool dup = false;
            for (const VectorStroke &ex : std::as_const(colour.strokes))
                if (ex.type == StrokeType::Invisible && samePoints(ex, b)) {
                    dup = true;
                    break;
                }
            if (dup)
                continue;
            colour.strokes.push_back(b);
            ++w.added;
        }
        if (w.added > 0)
            work.push_back(w);
    }
    const bool hide = options.hideTraceLayer && def->visible;
    if (work.isEmpty() && !hide)
        return 0; // Nothing to do: no empty undo step
    int created = 0;
    doc->beginMacro(QCoreApplication::translate("wp::TraceLines", "Convert Trace Lines"));
    for (const Work &w : std::as_const(work)) {
        Drawing *d = l->findDrawing(w.name);
        if (!d)
            continue;
        *d = w.after;
        created += w.added;
        doc->commitDrawing(layerUid, w.name, w.before,
            QCoreApplication::translate("wp::TraceLines", "Convert Trace Lines"));
    }
    if (hide)
        doc->modifySubLayer(layerUid, sub,
            QCoreApplication::translate("wp::TraceLines", "Hide Trace Layer"),
            [](SubLayerDef &s) { s.visible = false; });
    doc->endMacro();
    return created;
}

} // namespace wp::tracelines

namespace {

bool hasTrace(const wp::AppContext &c)
{
    const wp::Layer *l = c.doc ? c.doc->currentLayer() : nullptr;
    if (!l || !l->isDrawingLayer())
        return false;
    for (const wp::SubLayerDef &d : l->subLayers)
        if (d.role == wp::SubLayerDef::Role::ColourTrace)
            return true;
    return false;
}

} // namespace

WP_REGISTER_COMMAND({ "drawing.convertTraceLines",
    QT_TRANSLATE_NOOP("wp::Commands", "Convert Trace Lines to Paint Boundaries..."), "Drawing", 500,
    {},
    [](const wp::AppContext &c) {
        static wp::tracelines::ConvertOptions opts;
        QDialog dlg(c.window);
        dlg.setWindowTitle(QObject::tr("Convert Trace Lines"));
        auto *v = new QVBoxLayout(&dlg);
        auto *all = new QCheckBox(QObject::tr("All drawings of the layer"), &dlg);
        all->setChecked(opts.allDrawings);
        auto *hide = new QCheckBox(QObject::tr("Hide the trace layer afterwards"), &dlg);
        hide->setChecked(opts.hideTraceLayer);
        auto *box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
        v->addWidget(all);
        v->addWidget(hide);
        v->addWidget(box);
        QObject::connect(box, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
        QObject::connect(box, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
        if (dlg.exec() != QDialog::Accepted)
            return;
        opts.allDrawings = all->isChecked();
        opts.hideTraceLayer = hide->isChecked();
        const int n = wp::tracelines::convertTraceLines(c.doc, c.doc->currentLayerUid(), opts);
        if (n == 0)
            QMessageBox::information(c.window, QObject::tr("Convert Trace Lines"),
                QObject::tr("There are no new trace lines to convert."));
    },
    hasTrace })
