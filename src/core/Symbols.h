#pragma once

#include "core/Scene.h"

#include <QImage>
#include <QString>
#include <QVector>

namespace wp {

class Document;

// Symbols: building blocks with a small timeline of their own, kept once in the
// project as timelines that are no pages (Scene::symbol). A layer of type
// Instance shows one; change the symbol and every instance shows the change.
namespace symbols {

    constexpr int kMostNested = 12; // Symbols in symbols

    // Points every timeline the scene holds back to it. After timelines are
    // added, removed or swapped.
    void link(Scene &scene);

    // The symbol with this id, seen from any scene of the project; null when gone.
    const Scene *find(const Scene &scene, Uid id);
    // All symbols of the project by name, the open one included.
    QVector<const Scene *> all(const Scene &scene);
    // True when `outer` is `inner` or shows it, directly or further down.
    bool shows(const Scene &scene, Uid outer, Uid inner);
    // How many instance layers show it, in all pages and symbols.
    int uses(const Scene &scene, Uid id);
    // True when every frame of an instance with these settings looks the same.
    bool isStill(const Scene &scene, const SymbolInstance &instance);

    // What is drawn in a symbol over all its frames, in its own coordinates.
    QRectF bounds(const Scene &scene, const Scene &symbol);
    // One frame of it fitted into `size`.
    QImage picture(const Scene &scene, const Scene &symbol, int frame, const QSize &size,
        const QColor &background);

    // --- Changing (each is one undo step) ------------------------------------

    // The chosen layers become one symbol; an instance takes their place. Layers
    // of one folder only. Returns the instance, or null with `error` set.
    Layer *make(Document &doc, const QVector<Uid> &layers, const QString &name, QString *error = nullptr);
    // A new instance of a symbol, its middle at `stage` (null: where it was made),
    // above the current layer. Refused inside a symbol that it shows itself.
    Layer *place(Document &doc, Uid symbol, const QPointF *stage = nullptr, QString *error = nullptr);
    // The instance gets a copy of the symbol of its own.
    bool makeUnique(Document &doc, Uid layer);
    // The instance becomes a folder with ordinary layers that looks the same.
    Layer *unpack(Document &doc, Uid layer);
    bool rename(Document &doc, Uid symbol, const QString &name);
    bool setFolder(Document &doc, Uid symbol, const QString &folder);
    // Only a symbol that no instance shows.
    bool remove(Document &doc, Uid symbol);
    // A finished symbol scene, made elsewhere, joins the project. Its name is
    // numbered when taken. Returns its id.
    Uid add(Document &doc, std::unique_ptr<Scene> symbol);
    // The symbol and all it shows, as a project of its own (a file, a drag).
    std::unique_ptr<Scene> package(const Scene &scene, Uid id);
    // Adds a package. Symbols the project already has under the same id are
    // used as they are. Returns the id of the package's main symbol.
    Uid bring(Document &doc, const Scene &package);

} // namespace symbols

} // namespace wp
