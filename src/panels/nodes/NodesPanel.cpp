// The panel with the node graph, and the commands for it.
#include "panels/nodes/NodeEditor.h"

#include "app/CommandRegistry.h"
#include "app/PlaybackController.h"
#include "io/NodeJson.h"
#include "core/Document.h"
#include "panels/PanelRegistry.h"
#include "widgets/kit/Panel.h"

#include <QCoreApplication>
#include <QCursor>
#include <QInputDialog>
#include <QMenu>
#include <QVBoxLayout>

namespace wp {

namespace {

    QString tr(const char *text)
    {
        return QCoreApplication::translate("wp::NodesPanel", text);
    }

    // Puts a look before the picture, making nodes first where there are none.
    void addLook(Document &doc, const Look &look)
    {
        if (look.isEmpty())
            return;
        int group = 0;
        doc.modifyNodes(tr("Add Look"), [&](NodeGraph &g) {
            if (g.isEmpty())
                g = NodeGraph::fromLayers(doc.scene());
            group = looks::apply(g, look);
        });
        if (group)
            NodeSelection::of(&doc)->set({ group });
    }

    void looksMenu(QWidget *parent, Document &doc)
    {
        QMenu menu(parent);
        for (const QString &id : looks::builtinIds())
            menu.addAction(looks::builtinName(id), [&doc, id]() {
                addLook(doc, looks::builtin(id, doc.scene().frameCount));
            });
        const QStringList saved = io::savedLooks();
        if (!saved.isEmpty())
            menu.addSection(tr("Your looks"));
        for (const QString &name : saved)
            menu.addAction(name, [&doc, name]() { addLook(doc, io::loadLook(name)); });
        menu.addSeparator();
        auto *save = menu.addAction(tr("Save Chosen Nodes as a Look..."), [&doc, parent]() {
            const QSet<int> chosen = NodeSelection::of(&doc)->ids();
            const Node *one = chosen.size() == 1 ? doc.scene().nodes.node(*chosen.begin()) : nullptr;
            const QString name = QInputDialog::getText(parent, tr("Save Look"), tr("Name of the look"),
                QLineEdit::Normal, one ? one->name : QString())
                                     .trimmed();
            if (!name.isEmpty())
                io::saveLook(looks::from(doc.scene().nodes, chosen, name));
        });
        save->setEnabled(!looks::from(doc.scene().nodes, NodeSelection::of(&doc)->ids(), {}).isEmpty());
        if (!saved.isEmpty()) {
            auto *remove = menu.addMenu(tr("Remove a Saved Look"));
            for (const QString &name : saved)
                remove->addAction(name, [name]() { io::removeLook(name); });
        }
        menu.exec(QCursor::pos());
    }

    QWidget *makePanel(const AppContext &ctx, QWidget *parent)
    {
        auto *panel = new QWidget(parent);
        auto *v = new QVBoxLayout(panel);
        v->setContentsMargins(0, 0, 0, 0);
        v->setSpacing(0);
        auto *bar = new kit::PanelBar(panel);
        auto *editor = new NodeEditor(ctx.doc, ctx.playback, panel);
        Document *doc = ctx.doc;
        auto *add = bar->add(QStringLiteral("actions/add"), tr("Add a node (Tab). A list to choose from."),
            [editor]() { editor->openSearch(); });
        auto *frame = bar->add(QStringLiteral("nodes/frame"), tr("Frame. A coloured frame around the chosen nodes."),
            [editor]() { editor->addFrame(false); });
        auto *note = bar->add(QStringLiteral("nodes/note"), tr("Note. Words next to the nodes."),
            [editor]() { editor->addFrame(true); });
        bar->add(QStringLiteral("nodes/look"), tr("Looks. A finished treatment for the whole shot, or save your own."),
            [panel, doc]() { looksMenu(panel, *doc); });
        bar->addGap();
        auto *tidy = bar->add(QStringLiteral("nodes/tidy"), tr("Tidy up. Lines the nodes up from left to right."),
            [editor]() { editor->tidy(); });
        auto *fit = bar->add(QStringLiteral("actions/fit"), tr("Fit (F). Brings all nodes into view."),
            [editor]() { editor->fit(); });
        auto *back = bar->addRight(QStringLiteral("nodes/picture"), tr("Whole picture. Stops showing one node on the canvas."),
            [doc]() { viewNode(*doc, 0); });
        const auto refresh = [=]() {
            const bool any = !doc->scene().nodes.isEmpty();
            for (QWidget *b : { frame, note, tidy, fit })
                b->setEnabled(any);
            back->setEnabled(doc->viewOptions().viewNode != 0);
            Q_UNUSED(add);
        };
        QObject::connect(doc, &Document::nodesChanged, panel, refresh);
        QObject::connect(doc, &Document::viewOptionsChanged, panel, refresh);
        QObject::connect(doc, &Document::documentReset, panel, refresh);
        refresh();
        v->addWidget(bar);
        v->addWidget(editor, 1);
        return panel;
    }

} // namespace

WP_REGISTER_PANEL({ "nodes", QT_TRANSLATE_NOOP("wp::Panels", "Nodes"), Qt::BottomDockWidgetArea, false, 20,
    "bottom", makePanel })

WP_REGISTER_COMMAND({ "nodes.make", QT_TRANSLATE_NOOP("wp::Commands", "Make Nodes from the Layers"), "Scene", 600,
    {}, [](const AppContext &c) {
        const NodeGraph made = NodeGraph::fromLayers(c.doc->scene());
        c.doc->modifyNodes(tr("Make Nodes from the Layers"), [&made](NodeGraph &g) { g = made; });
    },
    [](const AppContext &c) { return c.doc->scene().nodes.isEmpty() && !c.doc->scene().symbol; }, {},
    "nodes/nodes" })

WP_REGISTER_COMMAND({ "nodes.remove", QT_TRANSLATE_NOOP("wp::Commands", "Remove All Nodes"), "Scene", 610, {},
    [](const AppContext &c) {
        viewNode(*c.doc, 0);
        c.doc->modifyNodes(tr("Remove All Nodes"), [](NodeGraph &g) { g = NodeGraph(); });
    },
    [](const AppContext &c) { return !c.doc->scene().nodes.isEmpty(); } })

WP_REGISTER_COMMAND({ "nodes.wholePicture", QT_TRANSLATE_NOOP("wp::Commands", "Show the Whole Picture"), "Scene",
    620, {}, [](const AppContext &c) { viewNode(*c.doc, 0); },
    [](const AppContext &c) { return c.doc->viewOptions().viewNode != 0; } })

WP_REGISTER_COMMAND({ "nodes.look.softGlow", QT_TRANSLATE_NOOP("wp::Commands", "Soft Glow"), "Scene/Looks", 630, {},
    [](const AppContext &c) { addLook(*c.doc, looks::builtin(QStringLiteral("softGlow"), c.doc->scene().frameCount)); } })
WP_REGISTER_COMMAND({ "nodes.look.window", QT_TRANSLATE_NOOP("wp::Commands", "Light from the Window"), "Scene/Looks", 631, {},
    [](const AppContext &c) { addLook(*c.doc, looks::builtin(QStringLiteral("window"), c.doc->scene().frameCount)); } })
WP_REGISTER_COMMAND({ "nodes.look.dusk", QT_TRANSLATE_NOOP("wp::Commands", "Dusk"), "Scene/Looks", 632, {},
    [](const AppContext &c) { addLook(*c.doc, looks::builtin(QStringLiteral("dusk"), c.doc->scene().frameCount)); } })
WP_REGISTER_COMMAND({ "nodes.look.rain", QT_TRANSLATE_NOOP("wp::Commands", "Rain Mood"), "Scene/Looks", 633, {},
    [](const AppContext &c) { addLook(*c.doc, looks::builtin(QStringLiteral("rain"), c.doc->scene().frameCount)); } })
WP_REGISTER_COMMAND({ "nodes.look.memory", QT_TRANSLATE_NOOP("wp::Commands", "Memory"), "Scene/Looks", 634, {},
    [](const AppContext &c) { addLook(*c.doc, looks::builtin(QStringLiteral("memory"), c.doc->scene().frameCount)); } })
WP_REGISTER_COMMAND({ "nodes.look.neon", QT_TRANSLATE_NOOP("wp::Commands", "Neon"), "Scene/Looks", 635, {},
    [](const AppContext &c) { addLook(*c.doc, looks::builtin(QStringLiteral("neon"), c.doc->scene().frameCount)); } })
WP_REGISTER_COMMAND({ "nodes.look.oldFilm", QT_TRANSLATE_NOOP("wp::Commands", "Old Film"), "Scene/Looks", 636, {},
    [](const AppContext &c) { addLook(*c.doc, looks::builtin(QStringLiteral("oldFilm"), c.doc->scene().frameCount)); } })
WP_REGISTER_COMMAND({ "nodes.look.focus", QT_TRANSLATE_NOOP("wp::Commands", "Focus Change"), "Scene/Looks", 637, {},
    [](const AppContext &c) { addLook(*c.doc, looks::builtin(QStringLiteral("focus"), c.doc->scene().frameCount)); } })

} // namespace wp
