#pragma once

#include "core/Types.h"

#include <QRectF>
#include <QString>
#include <QVector>

namespace wp {
class Document;
}

namespace wp::lettering {

// All the words of a project, as a translator reads them.
struct Line {
    int page = 0;
    QString pageName;
    Uid layer = 0;
    QString drawing;
    int art = 0;
    Uid subLayer = 0;
    int frame = 0; // Where the drawing shows first
    QString item; // lettering::Words
    Uid fill = 0; // The region of the letters
    QString kind; // The shape of a balloon, or "text"
    QString text;
    QRectF box; // Stage coordinates of its page

    // Stays the same while the object lives, also after saving and loading.
    QString key() const;
};

// In reading order: page by page, then top to bottom and left to right.
QVector<Line> lines(const Document &doc, bool allPages);

struct Change {
    QString page; // Name; empty: wherever the key is
    QString key;
    QString text;
};
struct Applied {
    int changed = 0;
    int unknown = 0; // No such text
    QString missing; // Characters the fonts lack
};
// New words for any pages, in one undo step. Balloons fit themselves again.
Applied apply(Document &doc, const QVector<Change> &changes, const QString &step);
// Replaces in every text that has it.
Applied replaceAll(Document &doc, const QString &find, const QString &with, bool allPages);

QByteArray toCsv(const QVector<Line> &lines);
QByteArray toJson(const QVector<Line> &lines);
// Reads either; nothing with the reason in `why` when the file is neither.
QVector<Change> readChanges(const QByteArray &data, QString *why);

} // namespace wp::lettering
