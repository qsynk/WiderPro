#pragma once

// A shot's node graph (docs/NODES.md). A plain value: Document keeps one copy
// per undo step.

#include "core/Layer.h"

#include <QColor>
#include <QPointF>
#include <QRectF>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVector>

namespace wp {

class Scene;

// Appended only: files name them, the editor counts them.
enum class NodeKind { Layer, Rest, Effect, Blend, Matte, Move, Colour, Time, Switch, Group, Output, Pass, Tones, InFront };

struct Node {
    int id = 0;
    NodeKind kind = NodeKind::Layer;
    QString name; // Empty: named after what it does
    QPointF pos; // Top left, in the editor's units
    bool off = false;
    Uid layer = 0; // Layer nodes
    // The effect of an Effect node; for the other kinds its parameters and keys.
    LayerEffect fx;
    int group = 0; // The Group node it is gathered in, 0: none
    bool open = false; // Group nodes: the members are shown
};

struct NodeLink {
    int from = 0;
    int to = 0;
    int input = 0;
    bool operator==(const NodeLink &) const = default;
};

// A coloured frame around nodes, or a note.
struct NodeFrame {
    int id = 0;
    QRectF rect;
    QString text;
    QColor colour;
    bool note = false;
};

class NodeGraph {
public:
    static constexpr double kWidth = 168; // Of a node, in the editor's units
    static constexpr double kHeight = 128;

    QVector<Node> nodes;
    QVector<NodeLink> links;
    QVector<NodeFrame> frames;
    QSet<Uid> known; // Layers that had their chance: they are not added on top
    int nextId = 1;

    bool isEmpty() const { return nodes.isEmpty(); }
    const Node *node(int id) const;
    Node *node(int id);
    // The node that feeds this input; 0 when nothing does.
    int source(int id, int input) const;
    const Node *mainOutput() const;
    QVector<const Node *> namedOutputs() const;

    static QStringList inputNames(NodeKind kind); // Untranslated keys: "below", ...
    static int inputCount(NodeKind kind) { return int(inputNames(kind).size()); }
    static bool hasOutput(NodeKind kind);
    static QString kindId(NodeKind kind); // "blend", never changes
    static std::optional<NodeKind> kindOf(const QString &id);
    static QString kindName(NodeKind kind); // Translated
    // With the parameters the kind starts with.
    static Node make(NodeKind kind);

    int add(Node node); // Gives it an id
    // False when there is no such node or input, or it would make a loop.
    bool canLink(int from, int to, int input) const;
    bool link(int from, int to, int input); // Takes the place of what was there
    void unlink(int to, int input);
    bool reaches(int from, int to) const;
    // Removes nodes and joins each line that went through one again.
    void remove(const QSet<int> &ids);
    // Puts an unlinked node into a line.
    bool insert(int id, const NodeLink &line);
    // Copies of these nodes with the lines between them; returns their ids.
    QVector<int> copy(const NodeGraph &from, const QSet<int> &ids, const QPointF &offset);
    // Columns by the distance to the output, no two nodes on one place.
    void tidy();
    // Opening makes room to the right where the members would cover others;
    // closing takes the room back.
    void setOpen(int group, bool open);
    // Members of a group, and of the groups inside it.
    QSet<int> members(int group) const;

    // The picture of the layers as nodes.
    static NodeGraph fromLayers(const Scene &scene);
};

} // namespace wp
