// The settings of the chosen node, in the same form as effects have.
#include "panels/nodes/NodeEditor.h"

#include "core/Document.h"
#include "core/EffectCatalog.h"
#include "panels/PanelRegistry.h"
#include "panels/effects/ParamEditors.h"
#include "widgets/OptionsForm.h"

#include <QCoreApplication>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>

namespace wp {

namespace {

    class NodeSettings : public QScrollArea {
        Q_OBJECT

    public:
        NodeSettings(Document *doc, QWidget *parent)
            : QScrollArea(parent)
            , m_doc(doc)
            , m_selection(NodeSelection::of(doc))
        {
            setObjectName(QStringLiteral("nodeSettings"));
            setWidgetResizable(true);
            setFrameShape(QFrame::NoFrame);
            setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
            connect(m_selection, &NodeSelection::changed, this, [this]() { schedule(); });
            connect(doc, &Document::nodesChanged, this, [this]() {
                if (!m_editing)
                    schedule();
            });
            connect(doc, &Document::currentFrameChanged, this, [this]() { schedule(); });
            connect(doc, &Document::layersChanged, this, [this]() { schedule(); });
            connect(doc, &Document::viewOptionsChanged, this, [this]() { schedule(); });
            connect(doc, &Document::documentReset, this, [this]() { schedule(); });
            rebuild();
        }

    protected:
        void showEvent(QShowEvent *e) override
        {
            QScrollArea::showEvent(e);
            rebuild();
        }

    private:
        void schedule()
        {
            if (m_pending || !isVisible())
                return;
            m_pending = true;
            QTimer::singleShot(0, this, [this]() {
                m_pending = false;
                rebuild();
            });
        }

        // A change of the chosen node. A drag of one setting is one undo step.
        void edit(int id, const QString &key, const std::function<void(Node &)> &fn)
        {
            m_editing = true;
            m_doc->modifyNodes(
                tr("Change Node"),
                [id, &fn](NodeGraph &g) {
                    if (Node *n = g.node(id))
                        fn(*n);
                },
                QStringLiteral("node-%1-%2").arg(id).arg(key));
            m_editing = false;
        }

        void set(int id, const QString &key, const QVariant &value)
        {
            const int frame = m_doc->currentFrame();
            edit(id, key, [&](Node &n) { n.fx.setParam(key, value, frame); });
        }

        // A number with a key button beside it.
        void number(OptionsForm *form, const Node &n, const QString &key, const QString &label, double min,
            double max, int decimals, const QString &suffix = {})
        {
            const int id = n.id, frame = m_doc->currentFrame();
            auto *slider = form->addSlider(label, min, max, n.fx.paramsAt(frame).value(key).toDouble(), decimals,
                [this, id, key](double v) { set(id, key, v); }, suffix);
            key_(slider, n, key);
        }

        // Words: the names of objects, with commas between.
        void name(OptionsForm *form, const Node &n, const QString &key, const QString &label)
        {
            const int id = n.id;
            auto *edit = new QLineEdit(n.fx.params.value(key).toString());
            connect(edit, &QLineEdit::editingFinished, this, [this, edit, id, key]() { set(id, key, edit->text()); });
            form->addWidget(label, edit);
        }

        void key_(kit::SliderBar *slider, const Node &n, const QString &key)
        {
            const int id = n.id, frame = m_doc->currentFrame();
            const bool here = n.fx.hasKeyAt(key, frame);
            auto *button = new kit::IconButton(here ? QStringLiteral("nodes/key-on") : QStringLiteral("nodes/key"),
                here ? tr("Remove key. The setting changes over time.")
                     : n.fx.isAnimated(key) ? tr("Add key. The setting changes over time.")
                                            : tr("Add key. Lets the setting change over time."));
            button->setObjectName(QStringLiteral("key-") + key);
            button->setExtent(20);
            button->setCheckable(true);
            button->setChecked(here);
            connect(button, &QToolButton::clicked, this, [this, id, key, here, frame]() {
                m_doc->modifyNodes(here ? tr("Remove Key") : tr("Add Key"), [&](NodeGraph &g) {
                    if (Node *x = g.node(id)) {
                        if (here)
                            x->fx.removeKey(key, frame);
                        else
                            x->fx.addKey(key, frame);
                    }
                });
            });
            slider->setTrailing(button);
        }

        void rebuild()
        {
            auto *body = new QWidget;
            auto *v = new QVBoxLayout(body);
            v->setContentsMargins(0, 0, 0, 0);
            v->setSpacing(0);
            const NodeGraph &graph = m_doc->scene().nodes;
            const Node *n = graph.node(m_selection->current());
            auto *form = new OptionsForm(body);
            if (!n) {
                form->addNote(graph.isEmpty() ? tr("No nodes yet. The picture is made from the layers.")
                                              : tr("Choose a node to see its settings."));
            } else {
                fill(form, *n);
            }
            form->addStretch();
            v->addWidget(form);
            setWidget(body);
        }

        void fill(OptionsForm *form, const Node &n)
        {
            const int id = n.id, frame = m_doc->currentFrame();
            const QVariantMap p = n.fx.paramsAt(frame);
            form->addSection(n.kind == NodeKind::Effect ? LayerEffect::typeName(n.fx.type)
                                                        : NodeGraph::kindName(n.kind));
            if (n.kind != NodeKind::Group) {
                form->addCheck(tr("Show on the canvas"), m_doc->viewOptions().viewNode == id,
                    [this, id](bool on) { viewNode(*m_doc, on ? id : 0); });
            }
            if (n.kind != NodeKind::Output && n.kind != NodeKind::Group)
                form->addCheck(tr("Switched on"), !n.off, [this, id](bool on) {
                    edit(id, QStringLiteral("off"), [on](Node &x) { x.off = !on; });
                });
            switch (n.kind) {
            case NodeKind::Blend: {
                QStringList modes { tr("As the layer") };
                for (int m = 0; m < int(BlendMode::PassThrough); ++m)
                    modes << blendModeName(BlendMode(m));
                form->addCombo(tr("Mode"), modes, p.value(QStringLiteral("mode")).toInt() + 1,
                    [this, id](int i) { set(id, QStringLiteral("mode"), i - 1); });
                number(form, n, QStringLiteral("strength"), tr("Strength"), 0, 100, 0, QStringLiteral(" %"));
                form->addNote(tr("Lays “above” on “below”. A mask lets it through only where the mask is."));
                break;
            }
            case NodeKind::Effect: {
                const EffectInfo *info = effectInfo(n.fx.type);
                if (!info)
                    break;
                for (const ParamSpec &spec : info->params) {
                    const QString key = spec.key;
                    if (spec.kind == ParamSpec::Kind::Number) {
                        auto *slider = form->addSlider(spec.label, spec.min, spec.max, p.value(key).toDouble(),
                            spec.decimals, [this, id, key](double v) { set(id, key, v); });
                        key_(slider, n, key);
                    } else {
                        addEffectParamEditors(form, { spec }, p, m_doc,
                            [this, id](const QString &k, const QVariant &value) { set(id, k, value); });
                    }
                }
                form->addNote(info->tip);
                break;
            }
            case NodeKind::Matte: {
                const int from = p.value(QStringLiteral("from")).toInt();
                form->addButtonRow(tr("From"), { tr("Shape"), tr("Brightness"), tr("Colour") }, from,
                    [this, id](int i) {
                        set(id, QStringLiteral("from"), i);
                        schedule();
                    });
                if (from == 2) {
                    form->addColor(tr("Colour"), p.value(QStringLiteral("colour")).value<QColor>(),
                        [this, id](const QColor &c) { set(id, QStringLiteral("colour"), c); });
                    number(form, n, QStringLiteral("tolerance"), tr("Tolerance"), 0, 100, 0, QStringLiteral(" %"));
                }
                form->addCheck(tr("Inverted"), p.value(QStringLiteral("invert")).toBool(),
                    [this, id](bool on) { set(id, QStringLiteral("invert"), on); });
                number(form, n, QStringLiteral("grow"), tr("Grow or shrink"), -60, 60, 0);
                number(form, n, QStringLiteral("soften"), tr("Soften"), 0, 100, 0);
                break;
            }
            case NodeKind::Pass: {
                form->addCombo(tr("Pass"), { tr("Finished picture"), tr("Colours"), tr("Shade"), tr("Lines"), tr("Depth"),
                                   tr("Chosen objects") },
                    p.value(QStringLiteral("pass")).toInt(), [this, id](int i) {
                        set(id, QStringLiteral("pass"), i);
                        schedule();
                    });
                if (p.value(QStringLiteral("pass")).toInt() == 4) {
                    number(form, n, QStringLiteral("near"), tr("Near"), 0, 100, 1, QStringLiteral(" m"));
                    number(form, n, QStringLiteral("far"), tr("Far"), 1, 400, 1, QStringLiteral(" m"));
                }
                if (p.value(QStringLiteral("pass")).toInt() == 5)
                    name(form, n, QStringLiteral("objects"), tr("Objects"));
                break;
            }
            case NodeKind::Tones: {
                number(form, n, QStringLiteral("steps"), tr("Steps"), 2, 4, 0);
                for (const auto &[key, label] : { std::pair<QString, QString> { QStringLiteral("light"), tr("Light") },
                         { QStringLiteral("mid"), tr("Middle") }, { QStringLiteral("dark"), tr("Dark") } })
                    form->addColor(label, p.value(key).value<QColor>(),
                        [this, id, key](const QColor &c) { set(id, key, c); });
                number(form, n, QStringLiteral("soft"), tr("Soft edge"), 0, 100, 0, QStringLiteral(" %"));
                form->addButtonRow(tr("In the shade"), { tr("Plain"), tr("Dots"), tr("Hatching") },
                    p.value(QStringLiteral("pattern")).toInt(), [this, id](int i) { set(id, QStringLiteral("pattern"), i); });
                number(form, n, QStringLiteral("dot"), tr("Pattern size"), 3, 60, 0);
                break;
            }
            case NodeKind::InFront: {
                number(form, n, QStringLiteral("distance"), tr("Nearer than"), 0, 100, 2, QStringLiteral(" m"));
                name(form, n, QStringLiteral("object"), tr("Or this object"));
                break;
            }
            case NodeKind::Move: {
                const Scene &s = m_doc->scene();
                number(form, n, QStringLiteral("x"), tr("Across"), -s.width, s.width, 0);
                number(form, n, QStringLiteral("y"), tr("Down"), -s.height, s.height, 0);
                number(form, n, QStringLiteral("turn"), tr("Turn"), -360, 360, 1, QStringLiteral("°"));
                number(form, n, QStringLiteral("size"), tr("Size"), 1, 400, 0, QStringLiteral(" %"));
                break;
            }
            case NodeKind::Colour: {
                const int kind = p.value(QStringLiteral("fill")).toInt();
                form->addButtonRow(tr("Fill"), { tr("Solid"), tr("Gradient"), tr("Round") }, kind,
                    [this, id](int i) {
                        set(id, QStringLiteral("fill"), i);
                        schedule();
                    });
                form->addColor(tr("Colour"), p.value(QStringLiteral("colour")).value<QColor>(),
                    [this, id](const QColor &c) { set(id, QStringLiteral("colour"), c); });
                if (kind)
                    form->addColor(tr("Second colour"), p.value(QStringLiteral("colour2")).value<QColor>(),
                        [this, id](const QColor &c) { set(id, QStringLiteral("colour2"), c); });
                if (kind == 1)
                    number(form, n, QStringLiteral("angle"), tr("Angle"), 0, 360, 0, QStringLiteral("°"));
                number(form, n, QStringLiteral("strength"), tr("Strength"), 0, 100, 0, QStringLiteral(" %"));
                break;
            }
            case NodeKind::Time: {
                const bool hold = p.value(QStringLiteral("mode")).toInt() == 1;
                form->addButtonRow(tr("Time"), { tr("Shift"), tr("Hold") }, hold, [this, id](int i) {
                    set(id, QStringLiteral("mode"), i);
                    schedule();
                });
                if (hold)
                    number(form, n, QStringLiteral("hold"), tr("Frame"), 1, m_doc->scene().frameCount, 0);
                else
                    number(form, n, QStringLiteral("shift"), tr("Frames later"), -48, 48, 0);
                break;
            }
            case NodeKind::Switch:
                number(form, n, QStringLiteral("which"), tr("Input"), 1, 4, 0);
                break;
            case NodeKind::Layer: {
                QStringList names;
                QVector<Uid> uids;
                for (const Layer *l : m_doc->scene().layersInOrder())
                    if (!l->selectionStore) {
                        names << l->name;
                        uids << l->uid;
                    }
                const int at = int(uids.indexOf(n.layer));
                if (at < 0)
                    form->addNote(tr("The layer was deleted. This node gives nothing; choose another layer."));
                form->addCombo(tr("Layer"), names, at, [this, id, uids](int i) {
                    if (i >= 0 && i < uids.size())
                        edit(id, QStringLiteral("layer"), [uid = uids[i]](Node &x) { x.layer = uid; });
                });
                if (at >= 0)
                    form->addNote(tr("Draw on the layer as always; its own settings are in Layer Properties."));
                break;
            }
            case NodeKind::Rest:
                form->addNote(tr("Every layer that has no node of its own."));
                break;
            case NodeKind::Group:
                groupName(form, n);
                group(form, n);
                break;
            case NodeKind::Output:
                if (n.name.isEmpty()) {
                    form->addNote(tr("What arrives here is the picture: on the canvas, in playback and in exports."));
                    break;
                }
                groupName(form, n);
                form->addNote(tr("Exported with picture sequences as a pass of its own."));
                break;
            }
        }

        void groupName(OptionsForm *form, const Node &n)
        {
            const int id = n.id;
            auto *name = new QLineEdit(n.name.isEmpty() ? tr("Group") : n.name);
            connect(name, &QLineEdit::editingFinished, this, [this, id, name]() {
                const QString text = name->text().trimmed();
                const Node *x = m_doc->scene().nodes.node(id);
                if (x && !text.isEmpty() && text != x->name)
                    edit(id, QStringLiteral("name"), [text](Node &y) { y.name = text; });
            });
            form->addWidget(tr("Name"), name);
        }

        // One switch for all of it, and the settings that matter of what is inside.
        void group(OptionsForm *form, const Node &n)
        {
            const NodeGraph &graph = m_doc->scene().nodes;
            QList<int> inside = graph.members(n.id).values();
            std::sort(inside.begin(), inside.end());
            if (inside.isEmpty())
                return;
            const bool on = std::any_of(inside.begin(), inside.end(), [&graph](int m) { return !graph.node(m)->off; });
            form->addCheck(tr("Switched on"), on, [this, inside](bool now) {
                m_doc->modifyNodes(tr("Switch Group Off or On"), [&](NodeGraph &g) {
                    for (int m : inside)
                        if (Node *x = g.node(m); x && x->kind != NodeKind::Group)
                            x->off = !now;
                });
            });
            form->addNote(tr("Double-click the group to open it. Its main settings:"));
            int shown = 0;
            for (int m : std::as_const(inside)) {
                const Node &x = *graph.node(m);
                if (shown == 6)
                    break;
                const QVariantMap p = x.fx.paramsAt(m_doc->currentFrame());
                if (x.kind == NodeKind::Effect) {
                    const EffectInfo *info = effectInfo(x.fx.type);
                    if (!info)
                        continue;
                    form->addSection(info->name);
                    // The first two settings are the ones turned most.
                    int numbers = 0;
                    for (const ParamSpec &spec : info->params)
                        if (spec.kind == ParamSpec::Kind::Number && numbers++ < 2)
                            number(form, x, spec.key, spec.label, spec.min, spec.max, spec.decimals);
                } else if (x.kind == NodeKind::Blend) {
                    const int mode = p.value(QStringLiteral("mode")).toInt();
                    form->addSection(mode < 0 ? NodeGraph::kindName(x.kind) : blendModeName(BlendMode(mode)));
                    number(form, x, QStringLiteral("strength"), tr("Strength"), 0, 100, 0, QStringLiteral(" %"));
                } else if (x.kind == NodeKind::Colour) {
                    form->addSection(NodeGraph::kindName(x.kind));
                    // Of a gradient that fades out, the end that is seen.
                    const bool second = p.value(QStringLiteral("fill")).toInt() != 0
                        && p.value(QStringLiteral("colour")).value<QColor>().alpha() == 0;
                    const QString key = second ? QStringLiteral("colour2") : QStringLiteral("colour");
                    form->addColor(tr("Colour"), p.value(key).value<QColor>(),
                        [this, m, key](const QColor &c) { set(m, key, c); });
                } else {
                    continue;
                }
                ++shown;
            }
        }

        Document *m_doc;
        NodeSelection *m_selection;
        bool m_pending = false;
        bool m_editing = false;
    };

} // namespace

WP_REGISTER_PANEL({ "nodesettings", QT_TRANSLATE_NOOP("wp::Panels", "Node Settings"), Qt::RightDockWidgetArea,
    false, 40, "", [](const AppContext &ctx, QWidget *parent) -> QWidget * { return new NodeSettings(ctx.doc, parent); } })

} // namespace wp

#include "NodeSettingsPanel.moc"
