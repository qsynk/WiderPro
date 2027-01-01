#pragma once

#include "core/Drawing.h"
#include "lettering/Balloon.h"

#include <QJsonObject>
#include <QSet>

#include <optional>

namespace wp {
class Document;
}

namespace wp::lettering {

// A balloon in a drawing is a few filled regions that belong together: the
// body, its outline, the outline of the letters and the letters. Each one's
// textSource names the balloon; the letters carry the description.

QString newId();
QString balloonId(const FillRegion &fill); // Empty: not part of a balloon
QStringList balloons(const ArtContent &art); // Ids, back to front

QJsonObject toJson(const Balloon &balloon);
Balloon balloonFromJson(const QJsonObject &object);

// The balloon `id` and where it stands (from its own places to the drawing's).
std::optional<Balloon> balloonOf(const ArtContent &art, const QString &id, QTransform *placement = nullptr);
Uid lettersOf(const ArtContent &art, const QString &id); // 0: none

// Makes the shapes of `balloon` anew, in the place of the old ones if there are
// any, and also those of the balloons linked with it.
Made put(ArtContent &art, const Balloon &balloon, const QTransform &placement);
void remove(ArtContent &art, const QString &id);
// A copy moved by `by` (drawing coordinates); its id.
QString duplicate(ArtContent &art, const QString &id, const QTransform &by);

// One outline around both. `a` gives colours and line width.
bool link(ArtContent &art, const QString &a, const QString &b);
void unlink(ArtContent &art, const QString &id);
// Another balloon whose body overlaps that of `id`, or empty.
QString overlapping(const ArtContent &art, const QString &id);

QString hit(const ArtContent &art, const QPointF &at); // Front-most balloon there
QRectF bounds(const ArtContent &art, const QString &id); // Body and tails, drawing coordinates

// With any part of a balloon, all of its parts.
QSet<Uid> whole(const ArtContent &art, const QSet<Uid> &uids);
// Pasted parts must not count as parts of the balloons already there.
void adopt(ArtContent &art, const QSet<Uid> &added);

// Words that can be changed: those of a balloon or of the text tool.
struct Words {
    QString id; // Stays the same as long as the object lives
    Uid fill = 0; // Of the letters
    bool balloon = false;
    QString text;
    QRectF box; // Drawing coordinates
};
QVector<Words> words(const ArtContent &art);
// Where text that stands on its own goes with new words: centred text keeps
// its middle and text aligned right its right edge. Returns the new placement.
QTransform anchored(const QJsonObject &source, const TextStyle &style, const Typeset &now);

// New words, set anew; false when there is no such text. `made` tells about fit
// and glyphs.
bool setWords(ArtContent &art, const QString &id, const QString &text, Made *made = nullptr);

// Where new balloons and texts go: the current layer when it takes shapes,
// else the vector layer "Lettering", which is made if there is none. Makes it
// current and returns it; 0 with the reason in `why`.
Uid useLetteringLayer(Document &doc, QString *why);
bool needsLetteringLayer(const Document &doc); // useLetteringLayer() would add one

} // namespace wp::lettering
