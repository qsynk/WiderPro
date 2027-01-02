#pragma once

#include "core/Scene.h"

#include <QHash>
#include <QImage>
#include <QPainter>

#include <functional>
#include <memory>

namespace wp {

// Many instances of one symbol: it is rendered once for each size and turn it
// is seen in and that picture is laid down again and again. A store lives for
// one render pass only, so it can never show anything old.
class SymbolPictures {
public:
    // Draws `symbol` at its `frame` with the painter's transform. False when a
    // picture would not look the same; the caller then draws it itself.
    // `draw` renders the symbol with a painter that is set up for it.
    bool paint(QPainter &p, const Scene &book, const Scene &symbol, int frame,
        const std::function<void(QPainter &)> &draw);

    // True when two instance layers among these show the same symbol.
    static bool worthIt(const Layer &parent);

private:
    struct Key {
        const Scene *symbol;
        int frame;
        qint64 a, b, c, d;
        int x, y;
        bool operator==(const Key &) const = default;
    };
    friend size_t qHash(const Key &k, size_t seed)
    {
        return qHashMulti(seed, k.symbol, k.frame, k.a, k.b, k.c, k.d, k.x, k.y);
    }
    struct Symbol {
        bool plain = false; // Composites the same from a picture
        QRectF bounds;
    };

    QHash<Key, QImage> m_pictures;
    QHash<const Scene *, Symbol> m_symbols;
    qsizetype m_bytes = 0;
};

} // namespace wp
