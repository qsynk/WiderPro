#include "core/PageImport.h"

#include "core/Document.h"
#include "core/Pages.h"
#include "core/Scene.h"
#include "core/Symbols.h"

#include <QCoreApplication>

#include <algorithm>
#include <cmath>
#include <functional>

namespace wp::pageimport {

namespace {

    QString tr(const char *text)
    {
        return QCoreApplication::translate("wp::PageImport", text);
    }

    AnimatedValue later(const AnimatedValue &value, int by)
    {
        if (!value.isAnimated() || !by)
            return value;
        AnimatedValue out = value;
        const QMap<int, Keyframe> keys = value.keys();
        out.clearKeys();
        for (Keyframe key : keys) {
            key.frame += by;
            out.setKey(key);
        }
        out.updateAutoTangents();
        return out;
    }

    // Puts a layer of the page on the frames [from, to) of a timeline with
    // `total` frames. What the page shows last is held.
    void place(Layer &layer, int from, int to, int total)
    {
        for (int c = 0; c < kChannelCount; ++c)
            layer.transform.channels[c] = later(layer.transform.channels[c], from);
        for (LayerEffect &effect : layer.effects)
            for (AnimatedValue &track : effect.tracks)
                track = later(track, from);
        if (layer.type == LayerType::Drawing) {
            QVector<QString> cells(total);
            const int had = int(layer.exposure.size());
            for (int f = from; f < std::min(to, total) && had; ++f)
                cells[f] = layer.exposure[std::min(f - from, had - 1)];
            layer.exposure = cells;
            layer.followLength = false;
            QMap<int, QString> notes;
            for (auto it = layer.cellNotes.cbegin(); it != layer.cellNotes.cend(); ++it)
                notes.insert(it.key() + from, it.value());
            layer.cellNotes = notes;
        } else if (!layer.isContainer() && (from > 0 || to < total)) {
            // Has no cels: it is switched on and off.
            AnimatedValue &opacity = layer.transform.channel(Channel::Opacity);
            if (!opacity.isAnimated()) {
                const auto key = [&opacity](int frame, double value) {
                    Keyframe k;
                    k.frame = frame;
                    k.value = value;
                    k.interp = Interpolation::Constant;
                    opacity.setKey(k);
                };
                const double full = opacity.baseValue();
                if (from > 0)
                    key(0, 0);
                key(from, full);
                if (to < total)
                    key(to, 0);
            }
        }
        for (const auto &child : layer.children)
            place(*child, from, to, total);
    }

    bool nothingIn(const Layer &layer)
    {
        if (layer.type != LayerType::Drawing)
            return layer.isContainer() && layer.children.empty();
        return layer.fileSource.isEmpty()
            && std::all_of(layer.drawings.begin(), layer.drawings.end(),
                [](const auto &named) { return named.second.isEmpty(); });
    }

    struct Page {
        QString name;
        const Scene *scene = nullptr;
        int from = 0, to = 0; // Frames
        double scale = 1;
        double y = 0; // Of its middle
        AnimatedValue way; // How it moves up, when it does
        double height() const { return scene->height * scale; }
    };

    double scaleOf(const Scene &page, int width, int height, Fit fit)
    {
        const double x = double(width) / page.width, y = double(height) / page.height;
        return fit == Fit::Width ? x : fit == Fit::Whole ? std::min(x, y) : 1.0;
    }

    // The page as one group, with its paper when that differs from the picture's.
    std::unique_ptr<Layer> groupOf(const Page &page, const QColor &background, int total)
    {
        auto group = std::make_unique<Layer>(LayerType::Group, page.name);
        group->uid = newUid();
        for (const auto &child : page.scene->root->children)
            if (!nothingIn(*child))
                group->addChild(child->clone(true));
        if (page.scene->backgroundColor != background && page.scene->backgroundColor.alpha() > 0) {
            auto paper = std::make_unique<Layer>(LayerType::Drawing, tr("Paper"));
            paper->uid = newUid();
            paper->artMode.fill(ArtMode::Vector);
            Drawing sheet;
            sheet.name = QStringLiteral("1");
            FillRegion fill;
            fill.uid = newUid();
            fill.path.addRect(page.scene->cameraRect());
            fill.color = freeColor(page.scene->backgroundColor);
            sheet.layer(ArtLayer::Underlay).fills.append(fill);
            paper->drawings.emplace(sheet.name, sheet);
            paper->exposure = { sheet.name };
            paper->locked = true;
            group->addChild(std::move(paper));
        }
        place(*group, page.from, page.to, total);
        group->transform.channel(Channel::PosY) = page.way;
        group->transform.channel(Channel::PosY).setBaseValue(page.y);
        group->transform.channel(Channel::ScaleX).setBaseValue(page.scale);
        group->transform.channel(Channel::ScaleY).setBaseValue(page.scale);
        group->expanded = false;
        return group;
    }

    void key(AnimatedValue &value, int frame, double to, Interpolation interp)
    {
        Keyframe k;
        k.frame = frame;
        k.value = to;
        k.interp = interp;
        value.setKey(k);
    }

} // namespace

void onFrames(Layer &layer, int from, int to, int total)
{
    place(layer, from, to, total);
}

void mergePalettes(PaletteList &into, const PaletteList &from)
{
    for (const Palette &p : from.palettes) {
        Palette *existing = into.findPalette(p.uid);
        if (!existing) {
            into.palettes.push_back(p);
            continue;
        }
        for (const Swatch &s : p.swatches)
            if (!existing->find(s.id))
                existing->swatches.push_back(s);
    }
}

Result bring(Document &doc, const Scene &from, const Options &options)
{
    Result out;
    const int width = doc.scene().width, height = doc.scene().height;
    const QColor background = doc.scene().backgroundColor;
    const int hold = std::clamp(options.hold, 1, 100000);
    QVector<Page> pages;
    int frame = options.arrange == Arrange::Scenes ? 0 : std::max(0, options.at);
    for (const QString &name : pages::names(from)) {
        if (!options.pages.isEmpty() && !options.pages.contains(name))
            continue;
        const Scene *scene = pages::find(from, name);
        if (!scene || scene->width < 1 || scene->height < 1)
            continue;
        Page page { name, scene, frame, 0, scaleOf(*scene, width, height, options.fit), 0, AnimatedValue() };
        page.to = frame + std::max(hold, scene->contentEnd() > 0 ? scene->contentEnd() + 1 : 0);
        if (options.arrange == Arrange::InTurn)
            frame = page.to;
        else if (options.arrange == Arrange::Strip)
            frame += hold;
        pages << page;
    }
    if (pages.isEmpty()) {
        out.error = tr("There are no pages to bring in.");
        return out;
    }
    if (frame > 1000000) {
        out.error = tr("That would be longer than an animation can be.");
        return out;
    }
    out.pages = int(pages.size());
    doc.beginMacro(out.pages == 1 ? tr("Bring In a Page") : tr("Bring In Pages"));
    doc.modifyPalettes(tr("Merge Palettes"), [&](PaletteList &list) { mergePalettes(list, from.palettes); });
    // The symbols the pages show come along; ids change only when taken.
    QHash<Uid, Uid> symbolIds;
    for (const Page &page : std::as_const(pages))
        page.scene->forEachLayer([&](Layer *l) {
            const Uid id = l->instance.symbol;
            if (l->type != LayerType::Instance || symbolIds.contains(id))
                return;
            const auto pack = symbols::package(from, id);
            symbolIds.insert(id, pack ? symbols::bring(doc, *pack) : id);
        });
    const auto pointAt = [&symbolIds](Layer &group) {
        std::function<void(Layer &)> walk = [&](Layer &l) {
            if (l.type == LayerType::Instance)
                l.instance.symbol = symbolIds.value(l.instance.symbol, l.instance.symbol);
            for (const auto &child : l.children)
                walk(*child);
        };
        walk(group);
    };

    if (options.arrange == Arrange::Scenes) {
        QString first;
        for (Page &page : pages) {
            auto scene = Scene::createDefault();
            scene->width = width;
            scene->height = height;
            scene->fps = doc.scene().fps;
            scene->backgroundColor = background;
            scene->palettes = doc.scene().palettes;
            while (!scene->root->children.empty())
                scene->root->takeChild(0);
            scene->setFrameCount(page.to);
            auto group = groupOf(page, background, page.to);
            pointAt(*group);
            group->expanded = true;
            out.groups << group->uid;
            scene->root->addChild(std::move(group));
            const QString name = doc.addTimelineScene(page.name, std::move(scene));
            if (first.isEmpty())
                first = name;
            out.end = std::max(out.end, page.to);
        }
        doc.switchTimeline(first);
        doc.endMacro();
        return out;
    }

    out.end = frame;
    const int total = std::max(frame, doc.scene().frameCount);
    if (total > doc.scene().frameCount)
        doc.setSceneSettings(width, height, doc.scene().fps, total, background);

    // The pages move, not the camera: so the canvas shows at each frame what
    // will be seen, and the camera stays free for the artist.
    AnimatedValue way; // Of the strip, upwards
    if (options.arrange == Arrange::Strip) {
        double y = -height / 2.0;
        for (Page &page : pages) {
            page.y = y + page.height() / 2;
            y += page.height();
        }
        // Like a reader who scrolls: a page for each hold, without a stop.
        const double furthest = std::max(0.0, y - height / 2.0);
        const int start = pages.first().from;
        for (const Page &page : pages)
            key(way, page.from, -std::min(page.y - page.height() / 2 + height / 2.0, furthest), Interpolation::Linear);
        key(way, std::max(start + 1, frame - 1), -furthest, Interpolation::Linear);
        // A page is there while it is seen, with a little to spare: a chapter
        // of a hundred parts is as light as three.
        for (Page &page : pages) {
            const double above = page.y - page.height() / 2 - height / 2.0, below = page.y + page.height() / 2 + height / 2.0;
            int begin = -1, end = start;
            for (int f = start; f < frame; ++f) {
                const double at = -way.valueAt(f);
                if (at < above || at > below)
                    continue;
                if (begin < 0)
                    begin = f;
                end = f + 1;
            }
            page.from = std::max(start, (begin < 0 ? start : begin) - 2);
            page.to = std::min(frame, end + 2);
        }
    } else {
        for (Page &page : pages) {
            const double reach = std::max(0.0, page.height() - height) / 2;
            page.y = reach; // Its top is seen
            if (!options.travel || reach < 1)
                continue;
            // Stands for a moment at the top and at the end.
            const int length = page.to - page.from, rest = length / 8;
            key(page.way, page.from + rest, reach, Interpolation::Smooth);
            key(page.way, std::max(page.from + rest + 1, page.to - 1 - rest), -reach, Interpolation::Smooth);
        }
    }

    // The first page lies on top, as what is drawn later lies below in the list.
    Uid parent = doc.rootLayer()->uid;
    int index = 0;
    if (const Layer *current = doc.currentLayer(); current && current->parent == doc.rootLayer())
        index = current->indexInParent();
    std::unique_ptr<Layer> strip;
    if (options.arrange == Arrange::Strip) {
        strip = std::make_unique<Layer>(LayerType::Peg, doc.scene().uniqueLayerName(tr("Strip")));
        strip->uid = out.strip = newUid();
        strip->transform.channel(Channel::PosY) = way;
        strip->expanded = pages.size() <= 12;
    }
    for (const Page &page : std::as_const(pages)) {
        auto group = groupOf(page, background, total);
        pointAt(*group);
        group->name = doc.scene().uniqueLayerName(page.name);
        out.groups << group->uid;
        if (strip)
            strip->addChild(std::move(group));
        else
            doc.insertLayer(std::move(group), parent, index++, tr("Bring In a Page"));
    }
    if (strip)
        doc.insertLayer(std::move(strip), parent, index, tr("Bring In a Page"));
    doc.endMacro();
    doc.setCurrentLayer(out.strip ? out.strip : out.groups.first());
    return out;
}

} // namespace wp::pageimport
