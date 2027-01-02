#pragma once

// Earlier states of single drawings, kept with the project so that one cel can
// be put back as it was (G191). A state is the whole drawing, packed as it is
// in the project file. Not part of undo: it is the record that stays when the
// undo steps are gone. Each timeline carries its own (Scene::history); the
// limit counts them all together.

#include "core/Drawing.h"

#include <QFuture>
#include <QHash>
#include <QString>
#include <QVector>

#include <memory>
#include <optional>

namespace wp {

class Document;
class Scene;

// One kept state. Never changes; packing may still be running on a thread.
class DrawingState {
public:
    // Packs `drawing` on another thread.
    DrawingState(const Drawing &drawing, Uid layer, const QString &name, qint64 when, quint64 id);
    // As read from a project file.
    DrawingState(const QByteArray &packed, Uid layer, const QString &name, qint64 when, quint64 id);

    const Uid layer;
    const QString name;
    const qint64 when; // Milliseconds since 1970
    const quint64 id; // Unique while the program runs

    QByteArray packed() const; // Waits until it is there
    qint64 bytes() const { return packed().size(); }
    std::optional<Drawing> drawing() const;

private:
    QByteArray m_packed;
    QFuture<QByteArray> m_future;
};

using DrawingStatePtr = std::shared_ptr<const DrawingState>;

class DrawingHistory {
public:
    QVector<DrawingStatePtr> states; // Oldest first

    QVector<DrawingStatePtr> of(Uid layer, const QString &name) const; // Newest first
    void rename(Uid layer, const QString &from, const QString &to);

    // Bytes of all timelines of the project may use; 0 keeps nothing.
    static void setLimit(qint64 bytes);
    static qint64 limit();
    static constexpr int kDefaultMegabytes = 20;

    // When the state before an edit is kept.
    static constexpr qint64 kPause = 5 * 60 * 1000; // After this long,
    static constexpr int kEdits = 25; // or this many edits

    struct Since {
        qint64 when = 0;
        int edits = 0;
    };
    QHash<QString, Since> since; // Per drawing, since its last kept state; not saved
};

namespace history {

    // Called for every committed edit of a drawing: keeps `before` when due.
    void record(Scene &scene, Uid layer, const QString &name, const std::optional<Drawing> &before,
        const std::optional<Drawing> &after);
    // Keeps this state now, unless it is the newest kept one already.
    bool keep(Scene &scene, Uid layer, const QString &name, const Drawing &drawing);
    // Drops the oldest states until the project is inside the limit.
    void trim(Scene &scene);
    qint64 bytes(const Scene &scene); // Of every timeline
    DrawingStatePtr find(const Scene &scene, quint64 id);

    // Puts the state back as one undo step; what is there now is kept first.
    bool putBack(Document &doc, quint64 id, QString *why = nullptr);
    // Keeps the drawing shown on the current layer.
    bool keepCurrent(Document &doc);

    quint64 newId();

} // namespace history

} // namespace wp
