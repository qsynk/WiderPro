#pragma once

#include "core/Document.h"

#include <QString>
#include <QVector>

#include <functional>

// What the Layers panel and the layer commands do with one or several layers.
// Every function is one undo step.
namespace wp::layerops {

// The layers a command works on: the ones chosen in the Layers panel (or in
// the timeline) when the current layer is one of them, else the current one.
// In the order they are stacked, front first.
QVector<Uid> selected(const Document &doc);
// What a click on `uid`'s row changes: all chosen layers when it is one of
// them, else only that one.
QVector<Uid> targets(const Document &doc, Uid uid);
// `uids` without layers that lie inside another one of them.
QVector<Uid> outermost(const Document &doc, const QVector<Uid> &uids);
// `uids` in stacking order, front first.
QVector<Uid> inOrder(const Document &doc, const QVector<Uid> &uids);

void modify(Document &doc, const QVector<Uid> &uids, const QString &text,
    const std::function<void(Layer &)> &fn);
// Opacity (0..100) of several layers at the current frame. Calls with the same
// non-zero `drag` become one undo step.
void setOpacity(Document &doc, const QVector<Uid> &uids, double percent, int drag = 0);
int newDragSerial();

// Like modify, but calls with the same non-zero `drag` become one undo step.
void modifyDragged(Document &doc, const QVector<Uid> &uids, const QString &text,
    const std::function<void(Layer &)> &fn, int drag);
// Holds each drawing layer's last drawing to the end, now and when the scene
// gets longer.
void setFollowLength(Document &doc, const QVector<Uid> &uids, bool on);
// Plays each drawing layer's drawings over and over.
void setLoop(Document &doc, const QVector<Uid> &uids, bool on);

void remove(Document &doc, const QVector<Uid> &uids);
void duplicate(Document &doc, const QVector<Uid> &uids);
// Moves the layers into `parent`, in front of its child `before` (0: to the
// back). Returns false when nothing would change.
bool move(Document &doc, const QVector<Uid> &uids, Uid parent, Uid before);
// Puts the layers into a new folder where the frontmost of them was.
Uid group(Document &doc, const QVector<Uid> &uids);

// Copies of the layers with the same names, timing and settings, but no art.
void duplicateWithoutDrawings(Document &doc, const QVector<Uid> &uids);
// The drawing layers with nothing drawn on any of their drawings.
QVector<Uid> emptyLayers(const Document &doc);
// The layers that are switched off.
QVector<Uid> hiddenLayers(const Document &doc);
// Deletes them, but never the last drawing layer or a locked one. Returns how
// many went.
int removeKeepingOne(Document &doc, const QVector<Uid> &uids);

// Solo shows these layers and dims or hides the rest, without changing any
// layer. An empty list shows everything again.
void setSolo(Document &doc, const QVector<Uid> &uids);
QVector<Uid> soloed(const Document &doc);
// Solos the layers chosen with `uid`; when they already are, ends solo.
void toggleSolo(Document &doc, Uid uid);
// How visible the other layers stay while soloing (0 hides them); remembered.
void setSoloDim(Document &doc, double opacity);
double savedSoloDim();

// Hides every layer that is not `uid`, around it or inside it. When that is
// already so, everything is shown again.
void showOnly(Document &doc, Uid uid);

} // namespace wp::layerops
