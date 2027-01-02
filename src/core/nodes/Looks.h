#pragma once

// A look: a few nodes that change a whole picture, under one name.

#include "core/nodes/NodeGraph.h"

#include <utility>

namespace wp {

struct Look {
    QString name;
    NodeGraph graph; // Without outputs and layers
    QVector<std::pair<int, int>> inputs; // Where the incoming picture goes: node, input
    int result = 0; // Whose picture the look gives
    bool isEmpty() const { return graph.isEmpty() || !result; }
};

namespace looks {

    QStringList builtinIds();
    QString builtinName(const QString &id); // Translated
    // `frames` is the length of the shot, for looks that change over it.
    Look builtin(const QString &id, int frames);

    // The chosen nodes as a look. Layers stay behind: what they fed takes the
    // picture. Empty when nothing is left.
    Look from(const NodeGraph &graph, const QSet<int> &chosen, const QString &name);

    // Puts the look before the main output, gathered in one group. Returns the
    // group, 0 when it cannot be put there.
    int apply(NodeGraph &graph, const Look &look);

} // namespace looks
} // namespace wp
