#pragma once
#include "core/Drawing.h"
#include "io/ProjectIO.h"

#include <QHash>

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <tuple>

namespace wp {
class Scene;
}

namespace wp::agent {

struct DrawingKey {
    QString timeline;
    Uid layer = 0;
    QString name;
    auto tie() const { return std::tie(timeline, layer, name); }
    bool operator<(const DrawingKey &o) const { return tie() < o.tie(); }
};

// What changed since the previous step. Taken on the UI thread by sharing the
// artwork (copy-on-write); all the work on it can happen on another thread.
struct StateChange {
    struct Item {
        DrawingKey key;
        std::optional<Drawing> drawing; // Null = deleted
    };
    // The project with only the drawings of the current frame.
    std::shared_ptr<const Scene> scene;
    QVector<Item> drawings;
    bool checkpoint = false; // `drawings` lists every drawing in the project
};

// Pictures by the SHA-256 of their PNG file.
using Blobs = QHash<QByteArray, QByteArray>;

// A recorded project in parts: the scene without drawings, and each drawing.
// The encoder and the replay both keep one, so a step stores only what
// changed: text as the bytes that differ, painted art as the changed pixels.
class ProjectState {
public:
    // Encoder: applies `change` and returns the bytes that repeat it. New
    // pictures go to `blobs`. Empty on failure.
    QByteArray encode(const StateChange &change, Blobs *blobs);

    // Replay: repeats encoded bytes. `picture` finds a stored PNG by its hash.
    // On failure the state is unchanged.
    using Find = std::function<QByteArray(const QByteArray &)>;
    bool apply(const QByteArray &bytes, const Find &picture);
    static bool isEncoded(const QByteArray &bytes); // Else: an older recording

    QByteArray projectJson() const; // The project file for this state
    // The project as a scene. Only the drawings shown at `frame` are read, and
    // what did not change since the last call is not read again.
    std::unique_ptr<Scene> scene(int frame) const;

    // Everything but the drawings, as project text, and a number that moves
    // when it changes.
    const QByteArray &outline() const { return m_scene.text; }
    quint64 outlineRevision() const { return m_outlineRevision; }

private:
    struct Picture {
        QByteArray png; // Set when the picture is exactly this file
        QImage pixels; // Decoded or patched pixels; null until needed
        QImage image() const;
        QByteArray file() const;
    };
    struct Part {
        QByteArray text; // JSON with tokens for the pictures
        QVector<Picture> pictures;
        mutable std::shared_ptr<const Drawing> read; // Of a drawing's part
    };
    // One part of a step, checked and ready to be put in place.
    struct Change {
        DrawingKey key;
        bool present = true;
        qint64 first = 0, last = 0;
        QByteArray middle;
        QVector<Picture> pictures;
    };
    void writePart(QDataStream &out, Part &part, const QByteArray &text,
        const QVector<QImage> &images, Blobs *blobs);
    static bool readPart(QDataStream &in, const Part *part, Change &change, const Find &picture);
    static void put(Part &part, Change &change);
    QByteArray filled(const Part &part) const; // Text with the pictures in place

    QByteArray m_nonce;
    Part m_scene;
    std::map<DrawingKey, Part> m_drawings;
    quint64 m_outlineRevision = 0;
    mutable std::shared_ptr<const Scene> m_parsed; // Of m_scene
};

} // namespace wp::agent
