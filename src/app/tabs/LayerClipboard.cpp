#include "app/tabs/LayerClipboard.h"

#include "app/CommandRegistry.h"
#include "app/LayerOps.h"
#include "app/MainWindow.h"
#include "core/Document.h"
#include "core/PageImport.h"
#include "core/Symbols.h"
#include "io/ProjectIO.h"

#include <QClipboard>
#include <QCoreApplication>
#include <QGuiApplication>
#include <QHash>
#include <QJsonDocument>
#include <QMimeData>

#include <algorithm>
#include <functional>

namespace wp::layerclipboard {

namespace {

    QString tr(const char *s)
    {
        return QCoreApplication::translate("wp::LayerClipboard", s);
    }

    void each(Layer &layer, const std::function<void(Layer &)> &fn)
    {
        fn(layer);
        for (const auto &child : layer.children)
            each(*child, fn);
    }

} // namespace

QByteArray copy(const Document &doc, const QVector<Uid> &chosen)
{
    const Scene &scene = doc.scene();
    QVector<Layer *> layers;
    for (Layer *l : scene.layersInOrder()) { // Front to back
        if (!chosen.contains(l->uid) || l->selectionStore)
            continue;
        const bool inside = std::any_of(layers.begin(), layers.end(),
            [l](const Layer *have) { return have->isAncestorOf(l); });
        if (!inside)
            layers << l;
    }
    if (layers.isEmpty())
        return {};
    Scene carrier;
    carrier.width = scene.width;
    carrier.height = scene.height;
    carrier.fps = scene.fps;
    carrier.frameCount = scene.frameCount;
    carrier.palettes = scene.palettes;
    carrier.root->stage = &carrier;
    for (Layer *l : std::as_const(layers))
        carrier.root->addChild(l->clone(false));
    // The symbols they show, and the ones those show.
    for (const Scene *symbol : symbols::all(scene)) {
        bool used = false;
        for (Layer *l : std::as_const(layers))
            each(*l, [&](Layer &x) {
                used = used
                    || (x.type == LayerType::Instance && symbols::shows(scene, x.instance.symbol, symbol->symbolId));
            });
        if (!used)
            continue;
        auto pack = symbols::package(scene, symbol->symbolId);
        pack->otherTimelines.clear();
        carrier.otherTimelines.emplace(pack->timelineName, std::move(pack));
    }
    carrier.timelineName = QStringLiteral("clipboard layers");
    symbols::link(carrier);
    return QJsonDocument(io::sceneToJson(carrier)).toJson(QJsonDocument::Compact);
}

QVector<Uid> paste(Document &doc, const QByteArray &bytes, QString *error)
{
    const auto fail = [error](const QString &why) {
        if (error)
            *error = why;
        return QVector<Uid>();
    };
    const auto carrier = io::sceneFromJson(QJsonDocument::fromJson(bytes).object(), error);
    if (!carrier || carrier->root->children.empty())
        return fail(tr("There are no layers to paste."));
    carrier->root->stage = carrier.get();
    // A symbol must not end up inside itself.
    if (doc.scene().symbol) {
        for (const Scene *symbol : symbols::all(*carrier))
            if (symbol->symbolId == doc.scene().symbolId)
                return fail(tr("A symbol cannot contain itself."));
    }

    const QString text = tr("Paste Layers");
    doc.beginMacro(text);
    doc.modifyPalettes(text,
        [&](PaletteList &list) { pageimport::mergePalettes(list, carrier->palettes); });
    QHash<Uid, Uid> ids;
    for (const Scene *symbol : symbols::all(*carrier)) {
        const auto pack = symbols::package(*carrier, symbol->symbolId);
        ids.insert(symbol->symbolId, symbols::bring(doc, *pack));
    }

    Uid parent = doc.rootLayer()->uid;
    int index = 0;
    if (const Layer *current = doc.currentLayer(); current && current->parent) {
        parent = current->parent->uid;
        index = current->indexInParent();
    }
    const int frames = doc.scene().frameCount;
    QVector<Uid> made;
    for (const auto &child : carrier->root->children) {
        auto copy = child->clone(true);
        copy->name = doc.scene().uniqueLayerName(child->name);
        each(*copy, [&](Layer &x) {
            if (x.type == LayerType::Instance)
                x.instance.symbol = ids.value(x.instance.symbol, x.instance.symbol);
            if (!x.isDrawingLayer())
                return;
            // What lasted to the end there lasts to the end here.
            const bool toTheEnd = !x.exposure.isEmpty() && !x.exposure.last().isEmpty();
            x.exposure.resize(frames);
            if (toTheEnd)
                Layer::holdLastDrawing(x.exposure);
        });
        if (const Layer *added = doc.insertLayer(std::move(copy), parent, index++, text))
            made << added->uid;
    }
    doc.endMacro();
    if (!made.isEmpty())
        doc.setCurrentLayer(made.first());
    return made;
}

} // namespace wp::layerclipboard

namespace wp {

namespace {

    const QMimeData *clipboardLayers()
    {
        const QMimeData *mime = QGuiApplication::clipboard()->mimeData();
        return mime && mime->hasFormat(QLatin1String(layerclipboard::kMime)) ? mime : nullptr;
    }

    void say(const AppContext &ctx, const QString &text)
    {
        if (auto *window = qobject_cast<MainWindow *>(ctx.window); window && !text.isEmpty())
            window->showStatus(text, 4000);
    }

} // namespace

WP_REGISTER_COMMAND({ "layer.copyLayers", QT_TRANSLATE_NOOP("wp::Commands", "Copy Layers"), "Layer", 870, {},
    [](const AppContext &ctx) {
        const QByteArray bytes = layerclipboard::copy(
            *ctx.doc, layerops::targets(*ctx.doc, ctx.doc->currentLayerUid()));
        if (bytes.isEmpty())
            return;
        auto *mime = new QMimeData;
        mime->setData(QLatin1String(layerclipboard::kMime), bytes);
        QGuiApplication::clipboard()->setMimeData(mime);
        say(ctx, QCoreApplication::translate("wp::LayerClipboard",
                     "Copied. Paste Layers puts them into this or another project."));
    },
    [](const AppContext &ctx) { return ctx.doc && ctx.doc->currentLayer(); } })
WP_REGISTER_COMMAND({ "layer.pasteLayers", QT_TRANSLATE_NOOP("wp::Commands", "Paste Layers"), "Layer", 871, {},
    [](const AppContext &ctx) {
        const QMimeData *mime = clipboardLayers();
        if (!mime) {
            say(ctx, QCoreApplication::translate("wp::LayerClipboard", "There are no layers to paste."));
            return;
        }
        QString why;
        if (layerclipboard::paste(*ctx.doc, mime->data(QLatin1String(layerclipboard::kMime)), &why).isEmpty())
            say(ctx, why);
    },
    [](const AppContext &ctx) { return ctx.doc != nullptr; } })

} // namespace wp
