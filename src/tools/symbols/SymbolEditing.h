#pragma once

#include "core/Types.h"

#include <QObject>
#include <QPointF>
#include <QString>
#include <QTransform>
#include <QVector>

class QPainter;

namespace wp {

class Document;

// Going into a symbol and back: which instances one came through, what lies
// dimmed behind while the symbol is edited, and what is under the pointer.
class SymbolEditing : public QObject {
    Q_OBJECT

public:
    struct Step {
        QString from; // The timeline one came from
        Uid instance = 0; // The layer that was entered; 0: opened from the library
        int frame = 0;
        QString into; // The symbol's timeline
    };

    static SymbolEditing &of(Document &doc);

    // Into the symbol of an instance layer.
    bool enter(Uid layer);
    // Into a symbol that is shown nowhere, or from the library.
    bool open(Uid symbol);
    // Back by `levels`; -1: all the way to the page.
    bool leave(int levels = 1);
    // Empty on a page.
    QVector<Step> path() const;

    // The instance layer that shows something at `stage`, the topmost first; 0 none.
    Uid instanceAt(const QPointF &stage) const;
    // The picture the open symbol stands in, faint, in the symbol's coordinates.
    void paintContext(QPainter &p) const;

signals:
    void changed(); // The path, or a name in it

private:
    explicit SymbolEditing(Document &doc);
    void check();

    Document &m_doc;
    mutable QVector<Step> m_steps;
};

} // namespace wp
