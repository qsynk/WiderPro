#include "panels/nodes/NodeEditor.h"

#include "app/PlaybackController.h"
#include "app/Theme.h"
#include "core/Document.h"
#include "core/EffectCatalog.h"
#include "widgets/kit/Kit.h"
#include "widgets/kit/Panel.h"

#include <QFrame>
#include <QKeyEvent>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMouseEvent>
#include <QNativeGestureEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QTouchEvent>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace wp {

namespace {

    constexpr double kHeader = 26;
    constexpr double kSocket = 5.5;
    constexpr double kMinZoom = 0.15, kMaxZoom = 2.5;
    constexpr QSize kThumbnail { 160, 90 };

    // Copied nodes, for this run of the program.
    NodeGraph &clipboard()
    {
        static NodeGraph g;
        return g;
    }

} // namespace

// ---------------------------------------------------------------------------

NodeSelection *NodeSelection::of(Document *doc)
{
    auto *s = doc->findChild<NodeSelection *>(Qt::FindDirectChildrenOnly);
    if (!s) {
        s = new NodeSelection(doc);
        QObject::connect(doc, &Document::documentReset, s, [s]() { s->set({}); });
    }
    return s;
}

void NodeSelection::set(const QSet<int> &ids, int current)
{
    if (!current && ids.size() == 1)
        current = *ids.begin();
    if (ids == m_ids && current == m_current)
        return;
    m_ids = ids;
    m_current = current;
    emit changed();
}

void viewNode(Document &doc, int id)
{
    ViewOptions view = doc.viewOptions();
    view.viewNode = id;
    doc.setViewOptions(view);
}

QVector<NodeChoice> nodeChoices(const Document &doc)
{
    QVector<NodeChoice> out;
    const QString basic = NodeEditor::tr("Combine");
    const auto add = [&out](const QString &text, const QString &note, const QString &words, Node n) {
        out.push_back({ text, note, words, std::move(n) });
    };
    add(NodeEditor::tr("Blend"), basic, NodeEditor::tr("mix merge over add screen multiply"),
        NodeGraph::make(NodeKind::Blend));
    add(NodeEditor::tr("Matte"), basic, NodeEditor::tr("mask alpha brightness colour key"),
        NodeGraph::make(NodeKind::Matte));
    add(NodeEditor::tr("Colour"), basic, NodeEditor::tr("fill gradient solid light"),
        NodeGraph::make(NodeKind::Colour));
    add(NodeEditor::tr("Tones"), basic, NodeEditor::tr("toon shade dots hatching steps"), NodeGraph::make(NodeKind::Tones));
    add(NodeEditor::tr("Move"), basic, NodeEditor::tr("place turn size transform"),
        NodeGraph::make(NodeKind::Move));
    add(NodeEditor::tr("Time"), basic, NodeEditor::tr("hold shift delay frame"),
        NodeGraph::make(NodeKind::Time));
    add(NodeEditor::tr("Switch"), basic, NodeEditor::tr("choose version"),
        NodeGraph::make(NodeKind::Switch));
    Node output = NodeGraph::make(NodeKind::Output);
    output.name = NodeEditor::tr("Pass");
    add(NodeEditor::tr("Extra output"), basic, NodeEditor::tr("pass export render"), output);
    add(NodeEditor::tr("Other layers"), NodeEditor::tr("Layers"), NodeEditor::tr("rest below"),
        NodeGraph::make(NodeKind::Rest));
    const std::function<void(const Layer &)> walk = [&](const Layer &parent) {
        for (const auto &l : parent.children) {
            if (l->selectionStore)
                continue;
            Node n = NodeGraph::make(NodeKind::Layer);
            n.layer = l->uid;
            add(l->name, NodeEditor::tr("Layer"), NodeEditor::tr("layer"), n);
            if (l->type == LayerType::Generator && l->generator.type == GeneratorSettings::Type::Space3D) {
                Node pass = NodeGraph::make(NodeKind::Pass);
                pass.layer = l->uid;
                add(NodeEditor::tr("3D pass of %1").arg(l->name), NodeEditor::tr("3D"), NodeEditor::tr("shade lines depth"), pass);
                Node front = NodeGraph::make(NodeKind::InFront);
                front.layer = l->uid;
                add(NodeEditor::tr("In front in %1").arg(l->name), NodeEditor::tr("3D"), NodeEditor::tr("depth matte behind"), front);
            }
            walk(*l);
        }
    };
    walk(*doc.scene().root);
    for (const EffectInfo &e : effectCatalog()) {
        Node n = NodeGraph::make(NodeKind::Effect);
        n.fx = LayerEffect::create(e.type);
        add(e.name, NodeEditor::tr("Effect"), e.words + u' ' + e.group, n);
    }
    return out;
}

// ---------------------------------------------------------------------------

NodeEditor::NodeEditor(Document *doc, PlaybackController *playback, QWidget *parent)
    : QWidget(parent)
    , m_doc(doc)
    , m_playback(playback)
    , m_selection(NodeSelection::of(doc))
{
    setObjectName(QStringLiteral("nodeEditor"));
    setFocusPolicy(Qt::StrongFocus);
    setMouseTracking(true);
    setAttribute(Qt::WA_AcceptTouchEvents);
    setMinimumSize(200, 140);

    m_make = new QPushButton(tr("Make nodes from the layers"), this);
    m_make->setObjectName(QStringLiteral("makeNodes"));
    m_make->setCursor(Qt::PointingHandCursor);
    connect(m_make, &QPushButton::clicked, this, &NodeEditor::makeFromLayers);

    m_thumbnailTimer.setSingleShot(true);
    connect(&m_thumbnailTimer, &QTimer::timeout, this, &NodeEditor::renderThumbnail);

    connect(doc, &Document::nodesChanged, this, [this]() {
        index();
        stale();
    });
    connect(doc, &Document::sceneChanged, this, &NodeEditor::stale);
    connect(doc, &Document::currentFrameChanged, this, &NodeEditor::stale);
    connect(doc, &Document::layersChanged, this, [this]() { update(); });
    connect(doc, &Document::viewOptionsChanged, this, [this]() { update(); });
    connect(doc, &Document::documentReset, this, [this]() {
        m_thumbnails.clear();
        m_cache.clear();
        closeSearch();
        m_fitWanted = true;
        index();
        stale();
    });
    connect(m_selection, &NodeSelection::changed, this, [this]() { update(); });
    connect(ThemeNotifier::instance(), &ThemeNotifier::themeChanged, this, [this]() { update(); });
    index();
}

const NodeGraph &NodeEditor::graph() const
{
    return m_doc->scene().nodes;
}

void NodeEditor::index()
{
    m_index.clear();
    for (int i = 0; i < graph().nodes.size(); ++i)
        m_index.insert(graph().nodes[i].id, i);
    m_linesStale = true;
    m_make->setVisible(graph().isEmpty());
    // Chosen nodes that are gone, after undo.
    QSet<int> still = m_selection->ids();
    still.removeIf([this](int id) { return !m_index.contains(id); });
    m_selection->set(still, still.contains(m_selection->current()) ? m_selection->current() : 0);
    if (m_doc->viewOptions().viewNode && !m_index.contains(m_doc->viewOptions().viewNode))
        viewNode(*m_doc, 0);
    update();
}

const Node *NodeEditor::find(int id) const
{
    const auto it = m_index.constFind(id);
    return it == m_index.cend() || *it >= graph().nodes.size() ? nullptr : &graph().nodes[*it];
}

int NodeEditor::shownAs(int id) const
{
    int shown = id;
    const Node *n = find(id);
    for (int depth = 0; n && n->group && depth < 100; ++depth) {
        n = find(n->group);
        if (n && !n->open)
            shown = n->id;
    }
    return shown;
}

QPointF NodeEditor::position(const Node &n) const
{
    return m_drag == Drag::Nodes && m_dragged.contains(n.id) ? n.pos + m_delta : n.pos;
}

QRectF NodeEditor::nodeRect(int id) const
{
    const Node *n = find(id);
    if (!n)
        return {};
    return QRectF(position(*n), QSizeF(NodeGraph::kWidth, NodeGraph::kHeight));
}

QRectF NodeEditor::openGroupRect(const Node &group) const
{
    QRectF r;
    for (int id : graph().members(group.id))
        if (const Node *n = find(id); n && !hidden(*n) && !(n->kind == NodeKind::Group && n->open))
            r |= nodeRect(id);
    if (r.isNull())
        return QRectF(position(group), QSizeF(NodeGraph::kWidth, NodeGraph::kHeight));
    return r.adjusted(-16, -34, 16, 16);
}

QRectF NodeEditor::frameRect(const NodeFrame &f) const
{
    if (m_frame == f.id && (m_drag == Drag::Frame || m_drag == Drag::FrameSize))
        return m_drag == Drag::Frame ? m_frameStart.translated(m_delta)
                                     : QRectF(m_frameStart.topLeft(),
                                           QSizeF(std::max(100.0, m_frameStart.width() + m_delta.x()),
                                               std::max(48.0, m_frameStart.height() + m_delta.y())));
    return f.rect;
}

QPointF NodeEditor::viewPos(const QPointF &g) const
{
    return g * m_zoom + m_offset;
}

QPointF NodeEditor::graphPos(const QPointF &v) const
{
    return (v - m_offset) / m_zoom;
}

QPointF NodeEditor::inputPoint(int id, int input) const
{
    const QRectF r = nodeRect(id);
    return viewPos({ r.left(), r.top() + kHeader + 18 + input * 28 });
}

QPointF NodeEditor::outputPoint(int id) const
{
    const QRectF r = nodeRect(id);
    return viewPos({ r.right(), r.top() + kHeader + 45 });
}

const QVector<NodeEditor::Line> &NodeEditor::lines() const
{
    if (!m_linesStale && m_drag != Drag::Nodes)
        return m_lines;
    m_lines.clear();
    m_lines.reserve(graph().links.size());
    QHash<int, QVector<int>> groupInputs; // What comes into each closed group
    for (const NodeLink &l : graph().links) {
        const int from = shownAs(l.from), to = shownAs(l.to);
        if (from == to)
            continue;
        int input = l.input;
        if (to != l.to) {
            // One dot for each picture that comes in, however often it is used.
            QVector<int> &sources = groupInputs[to];
            if (!sources.contains(from))
                sources.push_back(from);
            input = int(sources.indexOf(from));
        }
        m_lines.push_back({ l, graphPos(outputPoint(from)), graphPos(inputPoint(to, input)) });
    }
    m_linesStale = false;
    return m_lines;
}

QPainterPath NodeEditor::curve(const QPointF &from, const QPointF &to)
{
    const double pull = std::clamp(std::abs(to.x() - from.x()) / 2, 40.0, 140.0);
    QPainterPath path(from);
    path.cubicTo(from + QPointF(pull, 0), to - QPointF(pull, 0), to);
    return path;
}

// --- What is where ---------------------------------------------------------

int NodeEditor::nodeAt(const QPointF &view) const
{
    const QPointF at = graphPos(view);
    for (qsizetype i = graph().nodes.size(); i-- > 0;) {
        const Node &n = graph().nodes[i];
        if (!hidden(n) && !(n.kind == NodeKind::Group && n.open) && nodeRect(n.id).contains(at))
            return n.id;
    }
    return 0;
}

NodeEditor::Socket NodeEditor::socketAt(const QPointF &view) const
{
    const double reach = std::max(9.0, (kit::touch() ? 18.0 : 11.0) * std::min(1.0, m_zoom));
    const auto close = [&](const QPointF &at) { return QLineF(at, view).length() <= reach; };
    for (qsizetype i = graph().nodes.size(); i-- > 0;) {
        const Node &n = graph().nodes[i];
        if (hidden(n) || n.kind == NodeKind::Group)
            continue;
        if (NodeGraph::hasOutput(n.kind) && close(outputPoint(n.id)))
            return { n.id, -1 };
        for (int k = 0; k < NodeGraph::inputCount(n.kind); ++k)
            if (close(inputPoint(n.id, k)))
                return { n.id, k };
    }
    return {};
}

QRectF NodeEditor::eyeRect(const QRectF &r) const
{
    return QRectF(r.right() - kHeader, r.top(), kHeader, kHeader);
}

int NodeEditor::lineAt(const QPointF &view, int skipNode) const
{
    QPainterPathStroker stroker;
    stroker.setWidth(std::max(14.0, 20.0 * m_zoom) / m_zoom);
    const QPointF at = graphPos(view);
    const QVector<Line> &all = lines();
    for (int i = 0; i < all.size(); ++i) {
        if (all[i].link.from == skipNode || all[i].link.to == skipNode)
            continue;
        const QPainterPath c = curve(all[i].from, all[i].to);
        if (c.controlPointRect().adjusted(-12, -12, 12, 12).contains(at)
            && stroker.createStroke(c).contains(at))
            return i;
    }
    return -1;
}

int NodeEditor::frameAt(const QPointF &view, bool *corner) const
{
    const QPointF at = graphPos(view);
    for (qsizetype i = graph().frames.size(); i-- > 0;) {
        const NodeFrame &f = graph().frames[i];
        const QRectF r = frameRect(f);
        const bool onCorner = QRectF(r.bottomRight() - QPointF(18, 18), QSizeF(18, 18)).contains(at);
        // A frame is taken by its title or corner; inside it one can still pan.
        const bool onTitle = QRectF(r.topLeft(), QSizeF(r.width(), f.note ? r.height() : 24)).contains(at);
        if (onCorner || onTitle) {
            if (corner)
                *corner = onCorner;
            return f.id;
        }
    }
    return 0;
}

// --- Painting ----------------------------------------------------------------

QColor NodeEditor::kindColour(NodeKind kind) const
{
    switch (kind) {
    case NodeKind::Layer:
    case NodeKind::Rest:
        return QColor(70, 132, 230);
    case NodeKind::Effect:
        return QColor(160, 100, 220);
    case NodeKind::Matte:
        return QColor(30, 160, 150);
    case NodeKind::Colour:
        return QColor(220, 145, 40);
    case NodeKind::Pass:
    case NodeKind::InFront:
        return QColor(90, 120, 220);
    case NodeKind::Tones:
        return QColor(190, 90, 170);
    case NodeKind::Output:
        return QColor(60, 160, 80);
    default:
        return QColor(130, 138, 150);
    }
}

QString NodeEditor::title(const Node &n) const
{
    if (!n.name.isEmpty())
        return n.kind == NodeKind::Output ? tr("Output: %1").arg(n.name) : n.name;
    switch (n.kind) {
    case NodeKind::Layer: {
        const Layer *l = m_doc->scene().findLayer(n.layer);
        return l ? l->name : tr("Deleted layer");
    }
    case NodeKind::Effect:
        return LayerEffect::typeName(n.fx.type);
    case NodeKind::Output:
        return tr("Picture");
    case NodeKind::Blend: {
        const int mode = n.fx.params.value(QStringLiteral("mode")).toInt();
        return mode < 0 ? tr("Blend") : tr("Blend: %1").arg(blendModeName(BlendMode(mode)));
    }
    default:
        return NodeGraph::kindName(n.kind);
    }
}

QString NodeEditor::inputLabel(const QString &key) const
{
    if (key == QLatin1String("below"))
        return tr("below");
    if (key == QLatin1String("above"))
        return tr("above");
    if (key == QLatin1String("mask"))
        return tr("mask");
    if (key == QLatin1String("picture"))
        return tr("in");
    return key;
}

void NodeEditor::paintNode(QPainter &p, const Node &n)
{
    const ThemeColors &c = Theme::colors();
    const QRectF r = nodeRect(n.id);
    const bool chosen = m_selection->ids().contains(n.id);
    const bool seen = m_doc->viewOptions().viewNode == n.id;
    const QColor kind = kindColour(n.kind);

    p.setPen(QPen(chosen ? c.accent : c.border, chosen ? 2.5 : 1));
    p.setBrush(c.panel);
    p.drawRoundedRect(r, 9, 9);
    p.setPen(Qt::NoPen);
    p.setBrush(kind);
    p.drawRoundedRect(QRectF(r.left() + 7, r.top() + 8, 4, kHeader - 14), 2, 2);

    const bool eye = n.kind != NodeKind::Group;
    QFont font = p.font();
    font.setPixelSize(12);
    p.setFont(font);
    const Layer *layer = n.kind == NodeKind::Layer ? m_doc->scene().findLayer(n.layer) : nullptr;
    kit::drawLabel(p, QRectF(r.left() + 16, r.top(), r.width() - 16 - (eye ? kHeader : 8), kHeader),
        title(n), n.kind == NodeKind::Layer && !layer ? QColor(210, 70, 60) : c.text);
    if (eye) {
        const QRectF e = eyeRect(r);
        if (seen) {
            p.setBrush(c.accent);
            p.setPen(Qt::NoPen);
            p.drawRoundedRect(e.adjusted(3, 3, -3, -3), 5, 5);
        }
        // An eye, drawn here so it follows the zoom without blurring.
        const QPointF m = e.center();
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(seen ? Qt::white : c.textDim, 1.3));
        QPainterPath lid(m + QPointF(-7, 0));
        lid.quadTo(m + QPointF(0, -8), m + QPointF(7, 0));
        lid.quadTo(m + QPointF(0, 8), m + QPointF(-7, 0));
        p.drawPath(lid);
        p.drawEllipse(m, 2.2, 2.2);
    }

    const QRectF body(r.left() + 4, r.top() + kHeader, kThumbnail.width(), kThumbnail.height());
    const auto inside = n.kind == NodeKind::Group ? m_thumbnails.value(n.id).picture : QPixmap();
    if (n.kind == NodeKind::Group && inside.isNull()) {
        p.setPen(c.textDim);
        p.drawText(body, Qt::AlignCenter,
            (graph().members(n.id).size() == 1 ? tr("1 node") : tr("%1 nodes").arg(graph().members(n.id).size()))
                + QLatin1Char('\n') + tr("Double-click to open"));
    } else {
        // Squares behind, so that what is clear can be told from white.
        p.setPen(Qt::NoPen);
        p.setBrush(c.dark ? QColor(44, 46, 52) : QColor(232, 233, 236));
        p.drawRect(body);
        const auto it = m_thumbnails.constFind(n.id);
        if (it != m_thumbnails.cend() && !it->picture.isNull()) {
            QRectF at(QPointF(), QSizeF(it->picture.size())
                    .scaled(body.size(), Qt::KeepAspectRatio));
            at.moveCenter(body.center());
            p.setRenderHint(QPainter::SmoothPixmapTransform);
            p.drawPixmap(at, it->picture, it->picture.rect());
        }
    }
    if (n.off) {
        QColor veil = c.panel;
        veil.setAlpha(190);
        p.setBrush(veil);
        p.setPen(Qt::NoPen);
        p.drawRect(body);
        p.setPen(c.text);
        p.drawText(body, Qt::AlignCenter, tr("Off"));
    }

    // Dots, with their names where they can be read.
    const QStringList inputs = NodeGraph::inputNames(n.kind);
    font.setPixelSize(10);
    p.setFont(font);
    for (int i = 0; i < inputs.size(); ++i) {
        const QPointF at = graphPos(inputPoint(n.id, i));
        if (inputs.size() > 1 && m_zoom >= 0.55) {
            const QString text = inputLabel(inputs[i]);
            const double w = p.fontMetrics().horizontalAdvance(text) + 8;
            const QRectF pill(at.x() + 8, at.y() - 8, w, 16);
            QColor back = c.panel;
            back.setAlpha(225);
            p.setPen(Qt::NoPen);
            p.setBrush(back);
            p.drawRoundedRect(pill, 4, 4);
            p.setPen(c.textDim);
            p.drawText(pill, Qt::AlignCenter, text);
        }
        p.setPen(QPen(c.panel, 1.5));
        p.setBrush(graph().source(n.id, i) ? c.text : c.textDim);
        p.drawEllipse(at, kSocket, kSocket);
    }
    if (n.kind == NodeKind::Group) {
        // A dot where each line from outside comes in, and how many are inside.
        const QSet<int> members = graph().members(n.id);
        QVector<int> sources;
        for (const NodeLink &l : graph().links)
            if (members.contains(l.to) && !members.contains(l.from) && !sources.contains(shownAs(l.from)))
                sources.push_back(shownAs(l.from));
        p.setPen(QPen(c.panel, 1.5));
        p.setBrush(c.text);
        for (int i = 0; i < sources.size(); ++i)
            p.drawEllipse(graphPos(inputPoint(n.id, i)), kSocket, kSocket);
        const QString count = members.size() == 1 ? tr("1 node") : tr("%1 nodes").arg(members.size());
        const QRectF pill(r.right() - 58, r.bottom() - 22, 52, 16);
        QColor back = c.panel;
        back.setAlpha(225);
        p.setPen(Qt::NoPen);
        p.setBrush(back);
        p.drawRoundedRect(pill, 4, 4);
        p.setPen(c.textDim);
        if (!inside.isNull())
            p.drawText(pill, Qt::AlignCenter, count);
    }
    if (NodeGraph::hasOutput(n.kind) || n.kind == NodeKind::Group) {
        p.setPen(QPen(c.panel, 1.5));
        p.setBrush(c.text);
        p.drawEllipse(graphPos(outputPoint(n.id)), kSocket, kSocket);
    }
}

void NodeEditor::paintEvent(QPaintEvent *)
{
    const ThemeColors &c = Theme::colors();
    QPainter p(this);
    p.fillRect(rect(), c.base);
    p.setRenderHint(QPainter::Antialiasing);

    if (graph().isEmpty()) {
        p.setPen(c.textDim);
        p.drawText(QRect(12, 0, width() - 24, m_make->y() - 10), Qt::AlignHCenter | Qt::AlignBottom | Qt::TextWordWrap,
            tr("The picture is made from the layers.\nWith nodes you can add light and effects to parts of it."));
        return;
    }
    if (m_fitWanted && isVisible()) {
        m_fitWanted = false;
        fit();
    }
    p.save();
    p.translate(m_offset);
    p.scale(m_zoom, m_zoom);
    const QRectF visible(graphPos({}), graphPos(QPointF(width(), height())));

    for (const NodeFrame &f : graph().frames) {
        const QRectF r = frameRect(f);
        if (!r.intersects(visible))
            continue;
        QColor fill = f.colour;
        fill.setAlpha(f.note ? 60 : 30);
        QColor edge = f.colour;
        edge.setAlpha(170);
        p.setPen(QPen(edge, 1.2));
        p.setBrush(fill);
        p.drawRoundedRect(r, 10, 10);
        p.setPen(c.text);
        if (f.note)
            p.drawText(r.adjusted(10, 8, -10, -8), Qt::TextWordWrap, f.text);
        else
            kit::drawLabel(p, QRectF(r.left() + 10, r.top() + 2, r.width() - 20, 20), f.text, c.text);
        p.setPen(edge);
        for (int i = 1; i <= 3; ++i)
            p.drawLine(r.bottomRight() - QPointF(4 * i, 3), r.bottomRight() - QPointF(3, 4 * i));
    }
    for (const Node &n : graph().nodes) {
        if (n.kind != NodeKind::Group || !n.open || hidden(n))
            continue;
        const QRectF r = openGroupRect(n);
        p.setPen(QPen(c.textDim, 1.2, Qt::DashLine));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(r, 12, 12);
        kit::drawLabel(p, QRectF(r.left() + 12, r.top() + 4, r.width() - 24, 24),
            tr("%1  (double-click to close)").arg(title(n)), c.textDim);
    }

    const QVector<Line> &all = lines();
    for (int i = 0; i < all.size(); ++i) {
        const Line &l = all[i];
        if (!visible.intersects(QRectF(l.from, l.to).normalized().adjusted(-150, -10, 150, 10)))
            continue;
        const Node *to = find(l.link.to);
        const bool mask = to && NodeGraph::inputNames(to->kind).value(l.link.input) == QLatin1String("mask");
        const bool lit = i == m_dropLine || m_selection->ids().contains(l.link.from)
            || m_selection->ids().contains(l.link.to);
        p.setPen(QPen(lit ? c.accent : c.textDim, i == m_dropLine ? 4 : 2, mask ? Qt::DashLine : Qt::SolidLine,
            Qt::RoundCap));
        p.setBrush(Qt::NoBrush);
        p.drawPath(curve(l.from, l.to));
    }
    for (const Node &n : graph().nodes)
        if (!hidden(n) && !(n.kind == NodeKind::Group && n.open) && nodeRect(n.id).adjusted(-8, -8, 8, 8).intersects(visible))
        {
            // See-through while it hangs over a line, so that the line shows.
            p.setOpacity(m_dropLine >= 0 && m_dragged.contains(n.id) ? 0.55 : 1.0);
            paintNode(p, n);
        }
    p.setOpacity(1.0);

    if (m_drag == Drag::Wire && !m_wire.isNull()) {
        const QPointF start = graphPos(m_wire.input < 0 ? outputPoint(m_wire.node)
                                                        : inputPoint(m_wire.node, m_wire.input));
        const QPointF end = graphPos(m_pointer);
        p.setPen(QPen(c.accent, 2.5, Qt::SolidLine, Qt::RoundCap));
        p.setBrush(Qt::NoBrush);
        p.drawPath(m_wire.input < 0 ? curve(start, end) : curve(end, start));
    }
    p.restore();

    if (m_drag == Drag::Box) {
        QColor fill = c.accent;
        fill.setAlpha(35);
        p.setPen(c.accent);
        p.setBrush(fill);
        p.drawRect(m_box);
    }
    // How to go on, for whoever sees this the first time.
    p.setPen(c.textDim);
    QFont font = p.font();
    font.setPixelSize(kit::px(11));
    p.setFont(font);
    const QString hint = m_doc->viewOptions().viewNode
        ? tr("The canvas shows one node. Click its eye again for the whole picture.")
        : tr("Double-click or Tab: add  ·  Drag from dot to dot: connect  ·  Shift-drag: choose  ·  F: fit");
    p.drawText(rect().adjusted(8, 0, -8, -5), Qt::AlignLeft | Qt::AlignBottom,
        p.fontMetrics().elidedText(hint, Qt::ElideRight, width() - 16));
}

// --- Small pictures ----------------------------------------------------------

void NodeEditor::stale()
{
    ++m_change;
    m_linesStale = true;
    update();
    if (isVisible() && !graph().isEmpty() && !(m_playback && m_playback->isPlaying()))
        m_thumbnailTimer.start(180);
}

// One picture at a time, so that the program stays free to answer.
void NodeEditor::renderThumbnail()
{
    if (!isVisible() || graph().isEmpty() || (m_playback && m_playback->isPlaying()))
        return;
    if (m_drag != Drag::None) {
        m_thumbnailTimer.start(200);
        return;
    }
    const QRectF visible(graphPos({}), graphPos(QPointF(width(), height())));
    const Scene &scene = m_doc->scene();
    const qreal dpr = devicePixelRatioF();
    for (const Node &n : graph().nodes) {
        if ((n.kind == NodeKind::Group && n.open) || hidden(n) || m_thumbnails.value(n.id).seen == m_change
            || !nodeRect(n.id).intersects(visible))
            continue;
        const double scale = std::min(kThumbnail.width() * dpr / scene.width,
            kThumbnail.height() * dpr / scene.height);
        const int frame = m_doc->currentFrame();
        // A closed group shows what leaves it.
        int shows = n.id;
        if (n.kind == NodeKind::Group) {
            const QSet<int> members = graph().members(n.id);
            shows = 0;
            for (const NodeLink &l : graph().links)
                if (members.contains(l.from) && !members.contains(l.to))
                    shows = l.from;
        }
        QImage img;
        if (!shows) {
        } else if (n.kind == NodeKind::Output && n.name.isEmpty()) {
            img = Renderer::renderFrame(scene, frame, scale);
        } else {
            Renderer::Options options;
            options.output = true;
            options.nodeCache = &m_cache;
            Document *doc = m_doc;
            options.layerStamp = [doc](Uid uid) { return doc->layerGeneration(uid); };
            img = nodes::framePicture(scene, shows, frame, scale, options);
        }
        m_thumbnails[n.id] = { QPixmap::fromImage(img), m_change };
        update();
        m_thumbnailTimer.start(0);
        return;
    }
}

// --- Changes -----------------------------------------------------------------

void NodeEditor::change(const QString &text, const std::function<void(NodeGraph &)> &fn)
{
    m_doc->modifyNodes(text, fn);
}

void NodeEditor::makeFromLayers()
{
    const NodeGraph made = NodeGraph::fromLayers(m_doc->scene());
    m_fitWanted = true;
    change(tr("Make Nodes from the Layers"), [&made](NodeGraph &g) { g = made; });
}

void NodeEditor::tidy()
{
    change(tr("Tidy Up Nodes"), [](NodeGraph &g) { g.tidy(); });
    fit();
}

void NodeEditor::fit()
{
    QRectF all;
    for (const Node &n : graph().nodes)
        if (!hidden(n))
            all |= nodeRect(n.id);
    for (const NodeFrame &f : graph().frames)
        all |= f.rect;
    if (all.isNull())
        return;
    all.adjust(-24, -24, 24, 36);
    m_zoom = std::clamp(std::min(width() / all.width(), height() / all.height()), kMinZoom, 1.0);
    m_offset = QPointF(width() / 2.0, height() / 2.0) - all.center() * m_zoom;
    m_linesStale = true;
    stale();
}

// Not on top of another: the nearest free place below or above.
QPointF NodeEditor::freePlace(const QPointF &wanted, int self) const
{
    const QSizeF size(NodeGraph::kWidth, NodeGraph::kHeight);
    const auto free = [&](const QPointF &at) {
        return std::none_of(graph().nodes.begin(), graph().nodes.end(), [&](const Node &n) {
            return n.id != self && !hidden(n)
                && QRectF(n.pos, size).adjusted(-10, -10, 10, 10).intersects(QRectF(at, size));
        });
    };
    for (int i = 0; i < 60; ++i) {
        const QPointF at = wanted + QPointF(0, ((i + 1) / 2) * 40.0 * (i % 2 ? 1 : -1));
        if (free(at))
            return at;
    }
    return wanted;
}

int NodeEditor::add(Node node, std::optional<QPoint> at)
{
    // The first node must not blank the picture.
    if (graph().isEmpty())
        makeFromLayers();
    const QPointF where = graphPos(at ? QPointF(*at) : QPointF(width() / 2.0, height() / 2.0));
    node.pos = where - QPointF(NodeGraph::kWidth / 2, NodeGraph::kHeight / 2);
    node.pos = freePlace(node.pos, 0);
    // What was added is seen.
    const QRectF shown(viewPos(node.pos), QSizeF(NodeGraph::kWidth, NodeGraph::kHeight) * m_zoom);
    if (!graph().isEmpty() && !QRectF(rect()).adjusted(0, 0, 0, -18).contains(shown)) {
        const QPointF into(
            std::clamp(shown.left(), 4.0, std::max(4.0, width() - shown.width() - 4)),
            std::clamp(shown.top(), 4.0, std::max(4.0, height() - shown.height() - 22)));
        m_offset += into - shown.topLeft();
    }
    if (node.kind == NodeKind::Output) {
        const QString base = node.name;
        for (int i = 1;; ++i) {
            node.name = QStringLiteral("%1 %2").arg(base).arg(i);
            if (std::none_of(graph().nodes.begin(), graph().nodes.end(),
                    [&](const Node &n) { return n.name == node.name; }))
                break;
        }
    }
    int id = 0;
    change(tr("Add Node"), [&](NodeGraph &g) { id = g.add(node); });
    m_selection->set({ id });
    return id;
}

void NodeEditor::removeChosen()
{
    const QSet<int> ids = m_selection->ids();
    if (ids.isEmpty())
        return;
    change(tr("Delete Nodes"), [&ids](NodeGraph &g) { g.remove(ids); });
}

void NodeEditor::toggleChosen()
{
    const QSet<int> ids = m_selection->ids();
    if (ids.isEmpty())
        return;
    const bool off = std::any_of(ids.begin(), ids.end(), [this](int id) { return find(id) && !find(id)->off; });
    change(tr("Switch Nodes Off or On"), [&](NodeGraph &g) {
        for (int id : ids)
            if (Node *n = g.node(id); n && n->kind != NodeKind::Output)
                n->off = off;
    });
}

void NodeEditor::duplicateChosen()
{
    const QSet<int> ids = m_selection->ids();
    if (ids.isEmpty())
        return;
    QVector<int> made;
    change(tr("Duplicate Nodes"), [&](NodeGraph &g) {
        made = g.copy(g, ids, QPointF(30, NodeGraph::kHeight + 24));
        // The copies keep what fed the originals.
        const QVector<NodeLink> lines = g.links;
        QHash<int, int> now;
        int k = 0;
        for (const Node &n : std::as_const(g.nodes))
            if (ids.contains(n.id) && k < made.size())
                now.insert(n.id, made[k++]);
        for (const NodeLink &l : lines)
            if (now.contains(l.to) && !ids.contains(l.from))
                g.link(l.from, now.value(l.to), l.input);
    });
    m_selection->set(QSet<int>(made.begin(), made.end()));
}

void NodeEditor::copyChosen()
{
    NodeGraph &to = clipboard();
    to = NodeGraph();
    if (!m_selection->ids().isEmpty())
        to.copy(graph(), m_selection->ids(), {});
}

void NodeEditor::paste(const QPointF &at)
{
    const NodeGraph &from = clipboard();
    if (from.isEmpty())
        return;
    QPointF corner = from.nodes.first().pos;
    QSet<int> ids;
    for (const Node &n : from.nodes) {
        ids.insert(n.id);
        corner = QPointF(std::min(corner.x(), n.pos.x()), std::min(corner.y(), n.pos.y()));
    }
    if (graph().isEmpty())
        makeFromLayers();
    QVector<int> made;
    change(tr("Paste Nodes"), [&](NodeGraph &g) { made = g.copy(from, ids, graphPos(at) - corner); });
    m_selection->set(QSet<int>(made.begin(), made.end()));
}

void NodeEditor::addFrame(bool note)
{
    if (graph().isEmpty())
        return;
    QRectF r;
    for (int id : m_selection->ids())
        r |= nodeRect(id);
    if (note || r.isNull()) {
        const QPointF at = graphPos(QPointF(width() / 2.0, height() / 2.0));
        r = QRectF(at - QPointF(90, 40), QSizeF(180, note ? 80 : 160));
        // The nearest place in view that covers no node.
        const QRectF shown = QRectF(graphPos({}), graphPos(QPointF(width(), height() - 20)));
        double best = 1e18;
        const QRectF wanted = r;
        for (double y = shown.top() + 8; y + r.height() < shown.bottom(); y += 16)
            for (double x = shown.left() + 8; x + r.width() < shown.right(); x += 24) {
                const QRectF here(QPointF(x, y), wanted.size());
                const double away = QLineF(here.center(), wanted.center()).length();
                if (away < best
                    && std::none_of(graph().nodes.begin(), graph().nodes.end(), [&](const Node &n) {
                           return !hidden(n) && nodeRect(n.id).adjusted(-8, -8, 8, 8).intersects(here);
                       })) {
                    best = away;
                    r = here;
                }
            }
    } else {
        r.adjust(-14, -23, 14, 14);
    }
    int id = 0;
    change(note ? tr("Add Note") : tr("Add Frame"), [&](NodeGraph &g) {
        id = g.nextId++;
        g.frames.push_back({ id, r, note ? tr("Note") : tr("Frame"),
            note ? QColor(225, 180, 50) : QColor(90, 140, 220), note });
    });
    rename(0, id);
}

void NodeEditor::groupChosen()
{
    const QSet<int> ids = m_selection->ids();
    if (ids.isEmpty())
        return;
    QPointF corner(1e9, 1e9);
    for (int id : ids)
        if (const Node *n = find(id))
            corner = QPointF(std::min(corner.x(), n->pos.x()), std::min(corner.y(), n->pos.y()));
    int group = 0;
    change(tr("Group Nodes"), [&](NodeGraph &g) {
        Node n = NodeGraph::make(NodeKind::Group);
        n.pos = corner;
        group = g.add(n);
        for (int id : ids)
            if (Node *m = g.node(id); m && m->kind != NodeKind::Output && !ids.contains(m->group)) {
                g.node(group)->group = m->group;
                m->group = group;
            }
    });
    m_selection->set({ group });
}

void NodeEditor::ungroupChosen()
{
    const QSet<int> ids = m_selection->ids();
    change(tr("Ungroup Nodes"), [&ids](NodeGraph &g) {
        for (int id : ids) {
            const Node *group = g.node(id);
            if (!group || group->kind != NodeKind::Group)
                continue;
            const int parent = group->group;
            g.setOpen(id, true); // Room for what was inside
            for (Node &n : g.nodes)
                if (n.group == id)
                    n.group = parent;
            g.nodes.removeIf([id](const Node &n) { return n.id == id; });
        }
    });
}

void NodeEditor::rename(int node, int frame)
{
    if (m_renaming)
        m_renaming->deleteLater();
    const Node *n = find(node);
    QString text;
    QRectF at;
    if (n) {
        text = n->name.isEmpty() ? title(*n) : n->name;
        const QRectF r = nodeRect(node);
        at = QRectF(viewPos(r.topLeft()), viewPos(r.topRight() + QPointF(0, kHeader)));
    }
    for (const NodeFrame &f : graph().frames)
        if (f.id == frame) {
            text = f.text;
            at = QRectF(viewPos(f.rect.topLeft()), viewPos(f.rect.topRight() + QPointF(0, 26)));
        }
    if (at.isNull())
        return;
    auto *edit = new QLineEdit(text, this);
    m_renaming = edit;
    at.setWidth(std::max(at.width(), 140.0));
    at.setHeight(std::max(at.height(), double(kit::rowHeight())));
    edit->setGeometry(at.toRect());
    edit->show();
    edit->selectAll();
    edit->setFocus();
    edit->installEventFilter(this);
    connect(edit, &QLineEdit::editingFinished, this, [this, edit, node, frame, text]() {
        if (m_renaming != edit)
            return;
        m_renaming = nullptr;
        edit->deleteLater();
        const QString now = edit->text().trimmed();
        if (now == text || now.isEmpty())
            return;
        change(tr("Rename"), [&](NodeGraph &g) {
            if (Node *n = g.node(node))
                n->name = now;
            for (NodeFrame &f : g.frames)
                if (f.id == frame)
                    f.text = now;
        });
    });
}

// --- The search list ----------------------------------------------------------

void NodeEditor::openSearch(std::optional<QPoint> at)
{
    closeSearch();
    m_searchAt = at.value_or(rect().center());
    m_choices = nodeChoices(*m_doc);
    m_search = new QFrame(this);
    m_search->setObjectName(QStringLiteral("nodeSearch"));
    const ThemeColors &c = Theme::colors();
    m_search->setStyleSheet(QStringLiteral("#nodeSearch { background: %1; border: 1px solid %2; border-radius: 8px; }")
                                .arg(kit::card().name(), c.accent.name()));
    auto *v = new QVBoxLayout(m_search);
    v->setContentsMargins(6, 6, 6, 6);
    v->setSpacing(4);
    m_searchText = new QLineEdit(m_search);
    m_searchText->setObjectName(QStringLiteral("nodeSearchText"));
    m_searchText->setPlaceholderText(tr("Add: effect, blend, layer..."));
    m_searchText->installEventFilter(this);
    v->addWidget(m_searchText);
    m_searchList = new QListWidget(m_search);
    kit::makeFlat(m_searchList);
    m_searchList->setItemDelegate(new kit::RowDelegate(m_searchList));
    m_searchList->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    v->addWidget(m_searchList);
    connect(m_searchText, &QLineEdit::textChanged, this, &NodeEditor::filterSearch);
    connect(m_searchList, &QListWidget::itemClicked, this,
        [this](QListWidgetItem *item) { choose(item->data(Qt::UserRole).toInt()); });
    const QSize size(std::min(kit::px(280), width() - 8), std::min(kit::px(300), height() - 8));
    m_search->setGeometry(std::clamp(m_searchAt.x() - 20, 4, std::max(4, width() - size.width() - 4)),
        std::clamp(m_searchAt.y() - 20, 4, std::max(4, height() - size.height() - 4)), size.width(), size.height());
    filterSearch();
    m_search->show();
    m_searchText->setFocus();
}

void NodeEditor::closeSearch()
{
    if (!m_search)
        return;
    m_search->hide();
    m_search->deleteLater();
    m_search = nullptr;
    m_searchText = nullptr;
    m_searchList = nullptr;
    m_searchFor = {};
    setFocus();
}

void NodeEditor::filterSearch()
{
    if (!m_searchList)
        return;
    m_searchList->clear();
    const QStringList words = m_searchText->text().split(QLatin1Char(' '), Qt::SkipEmptyParts);
    // Names that begin with what was typed first, then names that hold it.
    for (int rank = 0; rank < 3; ++rank)
        for (int i = 0; i < m_choices.size(); ++i) {
            const NodeChoice &ch = m_choices[i];
            const int own = words.isEmpty() || ch.text.startsWith(words.join(u' '), Qt::CaseInsensitive) ? 0
                : std::all_of(words.begin(), words.end(), [&ch](const QString &w) { return ch.text.contains(w, Qt::CaseInsensitive); }) ? 1
                : std::all_of(words.begin(), words.end(), [&ch](const QString &w) {
                      return ch.text.contains(w, Qt::CaseInsensitive) || ch.words.contains(w, Qt::CaseInsensitive)
                          || ch.note.contains(w, Qt::CaseInsensitive);
                  }) ? 2
                     : 3;
            if (own != rank)
                continue;
            // Only what fits the line that was pulled.
            if (!m_searchFor.isNull()) {
                const bool fromOutput = m_searchFor.input < 0;
                if (fromOutput ? NodeGraph::inputCount(ch.node.kind) == 0 : !NodeGraph::hasOutput(ch.node.kind))
                    continue;
            }
            auto *item = new QListWidgetItem(ch.text, m_searchList);
            item->setData(Qt::UserRole, i);
            item->setData(kit::RowDelegate::NoteRole, ch.note);
        }
    m_searchList->setCurrentRow(0);
}

void NodeEditor::choose(int i)
{
    if (i < 0 || i >= m_choices.size())
        return;
    const Node node = m_choices[i].node;
    const Socket pulled = m_searchFor;
    const QPoint at = m_searchAt;
    closeSearch();
    m_doc->beginMacro(tr("Add Node"));
    const int id = add(node, at);
    if (!pulled.isNull())
        change(tr("Connect"), [&](NodeGraph &g) {
            if (pulled.input < 0) {
                g.link(pulled.node, id, 0);
            } else {
                g.link(id, pulled.node, pulled.input);
            }
        });
    m_doc->endMacro();
}

bool NodeEditor::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_searchText && m_searchText) {
        if (event->type() == QEvent::ShortcutOverride) {
            event->accept();
            return false;
        }
        if (event->type() == QEvent::KeyPress) {
            auto *k = static_cast<QKeyEvent *>(event);
            const int row = m_searchList->currentRow();
            if (k->key() == Qt::Key_Escape) {
                closeSearch();
                return true;
            }
            if (k->key() == Qt::Key_Down || k->key() == Qt::Key_Up) {
                m_searchList->setCurrentRow(std::clamp(row + (k->key() == Qt::Key_Down ? 1 : -1), 0,
                    std::max(0, m_searchList->count() - 1)));
                return true;
            }
            if (k->key() == Qt::Key_Return || k->key() == Qt::Key_Enter) {
                if (auto *item = m_searchList->currentItem())
                    choose(item->data(Qt::UserRole).toInt());
                return true;
            }
        }
    }
    if (watched == m_renaming && m_renaming && event->type() == QEvent::ShortcutOverride)
        event->accept();
    return false;
}

// --- The pointer -------------------------------------------------------------

void NodeEditor::mousePressEvent(QMouseEvent *event)
{
    setFocus();
    closeSearch();
    const QPointF pos = event->position();
    m_press = m_last = m_pointer = pos;
    m_moved = false;
    m_delta = {};
    m_dropLine = -1;
    if (event->button() == Qt::MiddleButton) {
        m_drag = Drag::Pan;
        return;
    }
    if (event->button() != Qt::LeftButton || graph().isEmpty())
        return;
    const bool more = event->modifiers() & (Qt::ShiftModifier | Qt::ControlModifier);

    if (const Socket s = socketAt(pos); !s.isNull()) {
        m_drag = Drag::Wire;
        m_wire = s;
        m_picked.reset();
        // Pulling at a connected input takes the line off.
        if (s.input >= 0)
            if (const int from = graph().source(s.node, s.input)) {
                m_picked = NodeLink { from, s.node, s.input };
                m_wire = { from, -1 };
            }
        update();
        return;
    }
    if (const int id = nodeAt(pos)) {
        const Node *n = find(id);
        if (n->kind != NodeKind::Group && eyeRect(nodeRect(id)).contains(graphPos(pos))) {
            viewNode(*m_doc, m_doc->viewOptions().viewNode == id ? 0 : id);
            return;
        }
        QSet<int> ids = m_selection->ids();
        if (more) {
            if (ids.contains(id))
                ids.remove(id);
            else
                ids.insert(id);
            m_selection->set(ids, ids.contains(id) ? id : 0);
        } else {
            if (!ids.contains(id))
                ids = { id };
            m_selection->set(ids, id);
        }
        m_drag = Drag::Nodes;
        m_dragged = m_selection->ids();
        for (int g : m_selection->ids())
            if (const Node *group = find(g); group && group->kind == NodeKind::Group)
                m_dragged += graph().members(g);
        return;
    }
    // The title of an open group takes all of it.
    for (const Node &n : graph().nodes)
        if (n.kind == NodeKind::Group && n.open && !hidden(n)) {
            const QRectF r = openGroupRect(n);
            if (QRectF(r.topLeft(), QSizeF(r.width(), 30)).contains(graphPos(pos))) {
                m_selection->set({ n.id });
                m_drag = Drag::Nodes;
                m_dragged = graph().members(n.id);
                m_dragged.insert(n.id);
                return;
            }
        }
    bool corner = false;
    if (const int f = frameAt(pos, &corner)) {
        m_frame = f;
        m_drag = corner ? Drag::FrameSize : Drag::Frame;
        m_dragged.clear();
        for (const NodeFrame &frame : graph().frames)
            if (frame.id == f) {
                m_frameStart = frame.rect;
                // A frame takes what lies in it along.
                if (!corner && !frame.note)
                    for (const Node &n : graph().nodes)
                        if (frame.rect.contains(nodeRect(n.id).center()))
                            m_dragged.insert(n.id);
            }
        return;
    }
    if (more) {
        m_drag = Drag::Box;
        m_box = QRectF(pos, pos);
        return;
    }
    m_drag = Drag::Pan;
}

void NodeEditor::mouseMoveEvent(QMouseEvent *event)
{
    const QPointF pos = event->position();
    m_pointer = pos;
    if (m_drag == Drag::None) {
        const Socket s = socketAt(pos);
        setCursor(!s.isNull() ? Qt::CrossCursor : Qt::ArrowCursor);
        return;
    }
    if (!m_moved && QLineF(pos, m_press).length() < 4)
        return;
    m_moved = true;
    switch (m_drag) {
    case Drag::Pan:
        m_offset += pos - m_last;
        break;
    case Drag::Nodes: {
        m_delta = (pos - m_press) / m_zoom;
        m_dropLine = -1;
        if (m_dragged.size() == 1) {
            const Node *n = find(*m_dragged.begin());
            const bool loose = n && NodeGraph::inputCount(n->kind) && NodeGraph::hasOutput(n->kind)
                && std::none_of(graph().links.begin(), graph().links.end(),
                    [n](const NodeLink &l) { return l.from == n->id || l.to == n->id; });
            if (loose)
                m_dropLine = lineAt(viewPos(nodeRect(n->id).center()), n->id);
        }
        break;
    }
    case Drag::Frame:
    case Drag::FrameSize:
        m_delta = (pos - m_press) / m_zoom;
        m_linesStale = true;
        break;
    case Drag::Box:
        m_box = QRectF(m_press, pos).normalized();
        break;
    default:
        break;
    }
    m_last = pos;
    update();
}

void NodeEditor::mouseReleaseEvent(QMouseEvent *event)
{
    const QPointF pos = event->position();
    const Drag drag = m_drag;
    const QPointF delta = m_delta;
    const QSet<int> dragged = m_dragged;
    const int dropLine = m_dropLine;
    // Positions from here on are the graph's own again.
    const std::optional<NodeLink> drop
        = dropLine >= 0 && dropLine < lines().size() ? std::optional<NodeLink>(lines()[dropLine].link) : std::nullopt;
    m_drag = Drag::None;
    m_dropLine = -1;
    m_linesStale = true;

    switch (drag) {
    case Drag::Nodes:
        if (m_moved) {
            bool made = false;
            m_doc->beginMacro(tr("Move Nodes"));
            change(tr("Move Nodes"), [&](NodeGraph &g) {
                for (Node &n : g.nodes)
                    if (dragged.contains(n.id))
                        n.pos += delta;
                // Into a line: the node takes the place of the one before it,
                // and that and all left of it move over to make room.
                if (drop && dragged.size() == 1 && g.insert(*dragged.begin(), *drop)) {
                    Node *n = g.node(*dragged.begin());
                    const Node *before = g.node(drop->from);
                    if (n && before && freePlace(n->pos, n->id) != n->pos) {
                        const QPointF place = before->pos;
                        for (Node &other : g.nodes)
                            if (other.id != n->id && other.pos.x() <= place.x() + 40)
                                other.pos.rx() -= NodeGraph::kWidth + 52;
                        n->pos = place;
                        made = true;
                    }
                }
            });
            m_doc->endMacro();
            // Room was made: everything stays in view.
            if (made) {
                QRectF all;
                for (const Node &n : graph().nodes)
                    all |= nodeRect(n.id);
                if (!QRectF(graphPos({}), graphPos(QPointF(width(), height()))).contains(all))
                    fit();
            }
        }
        break;
    case Drag::Frame:
    case Drag::FrameSize:
        if (m_moved) {
            m_drag = drag;
            m_delta = delta;
            QRectF now;
            for (const NodeFrame &f : graph().frames)
                if (f.id == m_frame)
                    now = frameRect(f);
            m_drag = Drag::None;
            change(tr("Change Frame"), [&](NodeGraph &g) {
                for (NodeFrame &f : g.frames)
                    if (f.id == m_frame)
                        f.rect = now;
                if (drag == Drag::Frame)
                    for (Node &n : g.nodes)
                        if (dragged.contains(n.id))
                            n.pos += delta;
            });
        }
        break;
    case Drag::Box: {
        QSet<int> ids = m_selection->ids();
        for (const Node &n : graph().nodes)
            if (!hidden(n) && m_box.intersects(QRectF(viewPos(nodeRect(n.id).topLeft()), viewPos(nodeRect(n.id).bottomRight()))))
                ids.insert(n.id);
        m_selection->set(ids);
        break;
    }
    case Drag::Pan:
        if (!m_moved && event->button() == Qt::LeftButton)
            m_selection->set({});
        else
            stale();
        break;
    case Drag::Wire: {
        const Socket from = m_wire;
        const std::optional<NodeLink> picked = m_picked;
        Socket to = socketAt(pos);
        // Let go on a node: take the dot that suits.
        if (to.isNull())
            if (const int id = nodeAt(pos); id && id != from.node) {
                const Node *n = find(id);
                if (from.input < 0) {
                    for (int k = 0; k < NodeGraph::inputCount(n->kind) && to.isNull(); ++k)
                        if (!graph().source(id, k))
                            to = { id, k };
                } else if (NodeGraph::hasOutput(n->kind)) {
                    to = { id, -1 };
                }
            }
        if (!m_moved)
            break;
        const bool joins = !to.isNull() && (from.input < 0) != (to.input < 0);
        const int out = from.input < 0 ? from.node : to.node;
        const Socket in = from.input < 0 ? to : from;
        if (joins && graph().canLink(out, in.node, in.input)) {
            change(tr("Connect"), [&](NodeGraph &g) {
                if (picked)
                    g.unlink(picked->to, picked->input);
                g.link(out, in.node, in.input);
            });
        } else if (to.isNull() && !nodeAt(pos)) {
            if (picked) {
                change(tr("Disconnect"), [&](NodeGraph &g) { g.unlink(picked->to, picked->input); });
            } else {
                openSearch(pos.toPoint());
                m_searchFor = from;
                filterSearch();
            }
        }
        break;
    }
    default:
        break;
    }
    m_picked.reset();
    m_wire = {};
    update();
}

void NodeEditor::mouseDoubleClickEvent(QMouseEvent *event)
{
    if (event->button() != Qt::LeftButton)
        return;
    const QPointF pos = event->position();
    if (!socketAt(pos).isNull())
        return;
    if (const int id = nodeAt(pos)) {
        const Node *n = find(id);
        if (eyeRect(nodeRect(id)).contains(graphPos(pos)))
            return;
        if (n->kind == NodeKind::Group) {
            change(tr("Open Group"), [id](NodeGraph &g) { g.setOpen(id, true); });
        } else if (n->kind == NodeKind::Layer && m_doc->scene().findLayer(n->layer)
            && graphPos(pos).y() > nodeRect(id).top() + kHeader) {
            m_doc->setCurrentLayer(n->layer);
        } else {
            rename(id, 0);
        }
        return;
    }
    for (const Node &n : graph().nodes)
        if (n.kind == NodeKind::Group && n.open && !hidden(n)) {
            const QRectF r = openGroupRect(n);
            if (QRectF(r.topLeft(), QSizeF(r.width(), 30)).contains(graphPos(pos))) {
                const int id = n.id;
                change(tr("Close Group"), [id](NodeGraph &g) { g.setOpen(id, false); });
                return;
            }
        }
    if (const int f = frameAt(pos, nullptr))
        rename(0, f);
    else
        openSearch(pos.toPoint());
}

void NodeEditor::wheelEvent(QWheelEvent *event)
{
    const double steps = event->angleDelta().y() / 120.0;
    const double zoom = std::clamp(m_zoom * std::pow(1.2, steps), kMinZoom, kMaxZoom);
    const QPointF at = event->position(), graphAt = graphPos(at);
    m_zoom = zoom;
    m_offset = at - graphAt * m_zoom;
    stale();
    event->accept();
}

bool NodeEditor::event(QEvent *event)
{
    if (event->type() == QEvent::ShortcutOverride && hasFocus()) {
        auto *k = static_cast<QKeyEvent *>(event);
        const bool edit = k->matches(QKeySequence::Copy) || k->matches(QKeySequence::Paste)
            || k->matches(QKeySequence::Cut) || k->matches(QKeySequence::SelectAll)
            || k->key() == Qt::Key_Delete || k->key() == Qt::Key_Backspace
            || (k->modifiers() == Qt::ControlModifier && (k->key() == Qt::Key_D || k->key() == Qt::Key_G))
            || (k->modifiers() == Qt::NoModifier && (k->key() == Qt::Key_F || k->key() == Qt::Key_M));
        if (edit) {
            event->accept();
            return true;
        }
    }
    if (event->type() == QEvent::NativeGesture) {
        auto *g = static_cast<QNativeGestureEvent *>(event);
        if (g->gestureType() == Qt::ZoomNativeGesture) {
            const QPointF at = g->position(), graphAt = graphPos(at);
            m_zoom = std::clamp(m_zoom * (1 + g->value()), kMinZoom, kMaxZoom);
            m_offset = at - graphAt * m_zoom;
            stale();
            return true;
        }
    }
    // Two fingers move and zoom; one finger is handled as the pointer.
    if (event->type() == QEvent::TouchBegin || event->type() == QEvent::TouchUpdate) {
        const auto &points = static_cast<QTouchEvent *>(event)->points();
        if (points.size() == 2) {
            const QPointF a = points[0].position(), b = points[1].position();
            const QPointF wa = points[0].lastPosition(), wb = points[1].lastPosition();
            const double before = QLineF(wa, wb).length(), now = QLineF(a, b).length();
            m_drag = Drag::None;
            if (before > 1) {
                const QPointF graphAt = graphPos((wa + wb) / 2);
                m_zoom = std::clamp(m_zoom * now / before, kMinZoom, kMaxZoom);
                m_offset = (a + b) / 2 - graphAt * m_zoom;
                stale();
            }
            event->accept();
            return true;
        }
    }
    return QWidget::event(event);
}

void NodeEditor::keyPressEvent(QKeyEvent *event)
{
    const int key = event->key();
    const bool ctrl = event->modifiers() & Qt::ControlModifier;
    if (key == Qt::Key_Tab) {
        const QPoint at = mapFromGlobal(QCursor::pos());
        openSearch(rect().contains(at) ? std::optional<QPoint>(at) : std::nullopt);
    } else if (event->matches(QKeySequence::Copy)) {
        copyChosen();
    } else if (event->matches(QKeySequence::Cut)) {
        copyChosen();
        removeChosen();
    } else if (event->matches(QKeySequence::Paste)) {
        const QPoint at = mapFromGlobal(QCursor::pos());
        paste(rect().contains(at) ? QPointF(at) : QPointF(width() / 2.0, height() / 2.0));
    } else if (event->matches(QKeySequence::SelectAll)) {
        QSet<int> all;
        for (const Node &n : graph().nodes)
            all.insert(n.id);
        m_selection->set(all);
    } else if (key == Qt::Key_Delete || key == Qt::Key_Backspace) {
        removeChosen();
    } else if (ctrl && key == Qt::Key_D) {
        duplicateChosen();
    } else if (ctrl && key == Qt::Key_G) {
        if (event->modifiers() & Qt::ShiftModifier)
            ungroupChosen();
        else
            groupChosen();
    } else if (key == Qt::Key_F && !ctrl) {
        fit();
    } else if (key == Qt::Key_M && !ctrl) {
        toggleChosen();
    } else if (key == Qt::Key_Escape) {
        if (m_doc->viewOptions().viewNode)
            viewNode(*m_doc, 0);
        else
            m_selection->set({});
    } else {
        QWidget::keyPressEvent(event);
    }
}

void NodeEditor::contextMenuEvent(QContextMenuEvent *event)
{
    if (graph().isEmpty())
        return;
    const QPoint pos = event->pos();
    const int id = nodeAt(pos);
    const int frame = id ? 0 : frameAt(pos, nullptr);
    QMenu menu(this);
    if (id) {
        if (!m_selection->ids().contains(id))
            m_selection->set({ id });
        const Node node = *find(id);
        if (node.kind == NodeKind::Group) {
            menu.addAction(tr("Open Group"), this, [this, id]() {
                change(tr("Open Group"), [id](NodeGraph &g) { g.setOpen(id, true); });
            });
            menu.addAction(tr("Ungroup"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_G), this,
                &NodeEditor::ungroupChosen);
        } else {
            const bool seen = m_doc->viewOptions().viewNode == id;
            menu.addAction(seen ? tr("Show the Whole Picture") : tr("Show This on the Canvas"), this,
                [this, id, seen]() { viewNode(*m_doc, seen ? 0 : id); });
        }
        menu.addAction(node.off ? tr("Switch On") : tr("Switch Off"), QKeySequence(Qt::Key_M), this,
            &NodeEditor::toggleChosen);
        menu.addAction(tr("Rename..."), this, [this, id]() { rename(id, 0); });
        menu.addSeparator();
        menu.addAction(tr("Duplicate"), QKeySequence(Qt::CTRL | Qt::Key_D), this, &NodeEditor::duplicateChosen);
        menu.addAction(tr("Copy"), QKeySequence(QKeySequence::Copy), this, &NodeEditor::copyChosen);
        menu.addAction(tr("Delete"), QKeySequence(Qt::Key_Delete), this, &NodeEditor::removeChosen);
        menu.addSeparator();
        menu.addAction(tr("Group"), QKeySequence(Qt::CTRL | Qt::Key_G), this, &NodeEditor::groupChosen);
        if (node.group)
            menu.addAction(tr("Take out of Its Group"), this, [this, id]() {
                change(tr("Take out of Group"), [id](NodeGraph &g) {
                    const Node *group = g.node(g.node(id)->group);
                    g.node(id)->group = group ? group->group : 0;
                });
            });
        menu.addAction(tr("Frame around Chosen"), this, [this]() { addFrame(false); });
    } else if (frame) {
        menu.addAction(tr("Rename..."), this, [this, frame]() { rename(0, frame); });
        static constexpr std::pair<const char *, QRgb> colours[]
            = { { QT_TR_NOOP("Blue"), 0xff5a8cdc }, { QT_TR_NOOP("Green"), 0xff50a862 },
                  { QT_TR_NOOP("Yellow"), 0xffe1b432 }, { QT_TR_NOOP("Red"), 0xffd25a50 },
                  { QT_TR_NOOP("Purple"), 0xffa06edc }, { QT_TR_NOOP("Grey"), 0xff8c929c } };
        auto *colour = menu.addMenu(tr("Colour"));
        for (const auto &[name, rgb] : colours)
            colour->addAction(tr(name), this, [this, frame, rgb]() {
                change(tr("Change Frame"), [frame, rgb](NodeGraph &g) {
                    for (NodeFrame &f : g.frames)
                        if (f.id == frame)
                            f.colour = QColor::fromRgb(rgb);
                });
            });
        menu.addAction(tr("Delete"), this, [this, frame]() {
            change(tr("Delete Frame"), [frame](NodeGraph &g) {
                g.frames.removeIf([frame](const NodeFrame &f) { return f.id == frame; });
            });
        });
    } else {
        menu.addAction(tr("Add..."), QKeySequence(Qt::Key_Tab), this, [this, pos]() { openSearch(pos); });
        auto *paste_ = menu.addAction(tr("Paste"), QKeySequence(QKeySequence::Paste), this,
            [this, pos]() { paste(pos); });
        paste_->setEnabled(!clipboard().isEmpty());
        menu.addAction(tr("Note"), this, [this]() { addFrame(true); });
        menu.addSeparator();
        menu.addAction(tr("Tidy Up"), this, &NodeEditor::tidy);
        menu.addAction(tr("Fit"), QKeySequence(Qt::Key_F), this, &NodeEditor::fit);
    }
    menu.exec(event->globalPos());
}

void NodeEditor::resizeEvent(QResizeEvent *)
{
    const QSize s = m_make->sizeHint();
    m_make->setGeometry((width() - s.width()) / 2, height() / 2, s.width(), std::max(s.height(), kit::rowHeight()));
    closeSearch();
}

void NodeEditor::showEvent(QShowEvent *)
{
    index();
    stale();
}

} // namespace wp
