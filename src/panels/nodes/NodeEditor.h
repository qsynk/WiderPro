#pragma once

// The node graph, drawn and handled (docs/NODES.md).

#include "core/nodes/NodeGraph.h"
#include "render/nodes/NodeRender.h"

#include <QElapsedTimer>
#include <QHash>
#include <QPixmap>
#include <QSet>
#include <QTimer>
#include <QWidget>

#include <optional>

class QFrame;
class QLineEdit;
class QListWidget;
class QPushButton;

namespace wp {

class Document;
class PlaybackController;

// Which nodes are chosen; shared by the editor and the settings panel.
class NodeSelection : public QObject {
    Q_OBJECT

public:
    static NodeSelection *of(Document *doc);
    const QSet<int> &ids() const { return m_ids; }
    // The one the settings show: the last chosen.
    int current() const { return m_current; }
    void set(const QSet<int> &ids, int current = 0);

signals:
    void changed();

private:
    using QObject::QObject;
    QSet<int> m_ids;
    int m_current = 0;
};

// The picture is shown of this node (0: the whole picture).
void viewNode(Document &doc, int id);

// One thing the search list can add.
struct NodeChoice {
    QString text;
    QString note; // Where it belongs
    QString words; // More to find it by
    Node node;
};
QVector<NodeChoice> nodeChoices(const Document &doc);

class NodeEditor : public QWidget {
    Q_OBJECT

public:
    NodeEditor(Document *doc, PlaybackController *playback, QWidget *parent = nullptr);

    void fit();
    void tidy();
    void makeFromLayers();
    // Opens the list at a point of the widget (the middle by default).
    void openSearch(std::optional<QPoint> at = {});
    void addFrame(bool note);
    void groupChosen();
    void ungroupChosen();
    void toggleChosen(); // Switched off and on
    void removeChosen();
    void duplicateChosen();
    void copyChosen();
    void paste(const QPointF &at);
    // Adds a node in the middle of the view, or at `at` (widget coordinates).
    int add(Node node, std::optional<QPoint> at = {});

    // For tests: widget coordinates of things.
    QPointF viewPos(const QPointF &graph) const;
    QPointF graphPos(const QPointF &view) const;
    QPointF inputPoint(int node, int input) const;
    QPointF outputPoint(int node) const;
    QRectF nodeRect(int node) const; // Graph coordinates
    double zoom() const { return m_zoom; }

    QSize sizeHint() const override { return QSize(600, 320); }

protected:
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void showEvent(QShowEvent *event) override;
    bool event(QEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;
    bool focusNextPrevChild(bool) override { return false; } // Tab opens the list

private:
    struct Socket {
        int node = 0;
        int input = -1; // -1: the output
        bool isNull() const { return !node; }
    };
    struct Line {
        NodeLink link;
        QPointF from, to; // Graph coordinates
    };
    enum class Drag { None, Pan, Nodes, Wire, Box, Frame, FrameSize };

    const NodeGraph &graph() const;
    void index(); // After the graph changed
    QPointF freePlace(const QPointF &wanted, int self) const;
    const Node *find(int id) const;
    // The closed group that stands for a node, or the node itself.
    int shownAs(int id) const;
    bool hidden(const Node &n) const { return shownAs(n.id) != n.id; }
    QPointF position(const Node &n) const; // With a running drag
    QRectF frameRect(const NodeFrame &f) const;
    QRectF openGroupRect(const Node &group) const;
    const QVector<Line> &lines() const;
    static QPainterPath curve(const QPointF &from, const QPointF &to);

    int nodeAt(const QPointF &view) const;
    Socket socketAt(const QPointF &view) const;
    QRectF eyeRect(const QRectF &node) const; // Graph coordinates
    int lineAt(const QPointF &view, int skipNode = 0) const;
    int frameAt(const QPointF &view, bool *corner) const;

    void paintNode(QPainter &p, const Node &n);
    QString title(const Node &n) const;
    QString inputLabel(const QString &key) const;
    QColor kindColour(NodeKind kind) const;

    void choose(int row);
    void closeSearch();
    void filterSearch();
    void rename(int node, int frame);
    void stale();
    void renderThumbnail();
    void change(const QString &text, const std::function<void(NodeGraph &)> &fn);

    Document *m_doc;
    PlaybackController *m_playback;
    NodeSelection *m_selection;
    double m_zoom = 1.0;
    QPointF m_offset { 40, 40 };
    bool m_fitWanted = true;

    Drag m_drag = Drag::None;
    QPointF m_press, m_last, m_pointer; // Widget coordinates
    QPointF m_delta; // Of dragged nodes, graph units
    bool m_moved = false;
    QSet<int> m_dragged;
    Socket m_wire; // Where the pulled line starts
    std::optional<NodeLink> m_picked; // The line that was taken off
    int m_dropLine = -1;
    int m_frame = 0; // Dragged frame
    QRectF m_frameStart;
    QRectF m_box;

    QHash<int, int> m_index;
    mutable QVector<Line> m_lines;
    mutable bool m_linesStale = true;

    QFrame *m_search = nullptr;
    QLineEdit *m_searchText = nullptr;
    QListWidget *m_searchList = nullptr;
    QVector<NodeChoice> m_choices;
    QPoint m_searchAt;
    Socket m_searchFor; // The pulled line the new node joins
    QLineEdit *m_renaming = nullptr;
    QPushButton *m_make = nullptr;

    struct Thumbnail {
        QPixmap picture;
        quint64 seen = 0; // The change it was made at
    };
    QHash<int, Thumbnail> m_thumbnails;
    nodes::Cache m_cache { 48 * 1024 * 1024 };
    quint64 m_change = 1;
    QTimer m_thumbnailTimer;
};

} // namespace wp
