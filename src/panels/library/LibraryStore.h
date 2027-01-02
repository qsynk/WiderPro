#pragma once

#include "core/Scene.h"

#include <QByteArray>
#include <QString>
#include <QStringList>

#include <memory>

class QMimeData;

namespace wp {

class Document;
class Layer;

// What the Library panel shows and does, without the panel: symbols of the
// project, symbols and layer templates kept on the computer, and the symbols
// that come with the program.
namespace library {

    inline constexpr const char *kSymbolExtension = "wpsym";
    inline constexpr const char *kSymbolMime = "application/x-widerpro-symbol";

    struct Entry {
        enum class Kind {
            Folder,
            Symbol, // Of the open project
            SymbolFile,
            TemplateFile,
            Builtin,
            // Further materials (Materials.h).
            Picture,
            Palette,
            Brush,
            Tone,
            Look,
            Model,
        };
        Kind kind = Kind::Folder;
        QString name;
        QString path; // A file or folder; of the project: the folder's name
        Uid symbol = 0;
        QString builtin;
        int uses = 0;
        QString key() const; // For favourites
    };

    // Symbols of the project in `folder` ("" = top), folders first.
    QVector<Entry> projectEntries(const Scene &scene, const QString &folder);
    // Of the computer: `dir` inside the library folder; at the top also the
    // built-in ones under "Built in" (dir = builtinFolder()).
    QVector<Entry> computerEntries(const QString &root, const QString &dir);
    QString builtinFolder();

    bool isFavourite(const QString &key);
    void setFavourite(const QString &key, bool on);

    // The symbol as a scene of its own, for pictures and for adding it.
    std::unique_ptr<Scene> load(const Scene &scene, const Entry &entry);
    // Puts it on the picture, its middle at `stage` (null: where it belongs).
    // Files and built-in ones join the project first; templates are inserted.
    Layer *put(Document &doc, const Entry &entry, const QPointF *stage = nullptr, QString *error = nullptr);
    // Keeps a symbol of the project on the computer. Returns the file.
    QString keep(const Scene &scene, Uid symbol, const QString &dir, QString *error = nullptr);

    // What a drag carries, so that it also works in another window.
    QMimeData *dragData(const Scene &scene, const Entry &entry);
    bool takesDrag(const QMimeData *mime);
    Layer *drop(Document &doc, const QMimeData *mime, const QPointF &stage, QString *error = nullptr);

} // namespace library

} // namespace wp
