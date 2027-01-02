#include "core/Document.h"
#include "panels/PanelRegistry.h"
#include "tools/ToolManager.h"
#include "tools/rig/RigTool.h"
#include "widgets/OptionsForm.h"

#include <QApplication>
#include <QComboBox>
#include <QLineEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QShowEvent>
#include <QTimer>

#include <algorithm>
#include <functional>

namespace wp {
namespace {
    class Panel final : public QScrollArea {
        Document *doc;
        RigTool *tool;
        QTimer timer;
        QString gesture;
        QString left, right;
        int last = 0;
        double blend = 0;
        bool mirror = false;
        void refresh()
        {
            if (isVisible())
                timer.start(0);
        }
        void change(const std::function<void(Rig &, Joint &, int)> &op, bool drag = false)
        {
            auto *l = doc->currentLayer();
            if (!l || !l->rig || l->isEffectivelyLocked())
                return;
            Rig r = *l->rig;
            if (tool->selected < 0 || tool->selected >= r.joints.size())
                return;
            if (drag && gesture.isEmpty())
                gesture = QString::number(newUid());
            op(r, r.joints[tool->selected], doc->currentFrame());
            doc->setRig(l->uid, r, tr("Edit Rig"), drag ? gesture : QString());
        }
        void populate()
        {
            if (!isVisible())
                return;
            if (!gesture.isEmpty())
                return;
            if (QApplication::mouseButtons() && underMouse()) {
                timer.start(40);
                return;
            }
            const int top = verticalScrollBar()->value();
            if (auto *old = takeWidget())
                old->deleteLater();
            auto *form = new OptionsForm;
            auto button = [=](const QString &name, const std::function<void()> &fn) {
                auto *b = new QPushButton(name);
                form->addFullWidthWidget(b);
                connect(b, &QPushButton::clicked, form, fn);
            };
            auto slider = [&](const QString &title, double lo, double hi, double value,
                              int decimals, auto op) {
                auto *s = form->addSlider(title, lo, hi, value, decimals, [this, op](double v) {
                    change([=](Rig &r, Joint &j, int f) { op(r, j, f, v); }, true);
                });
                connect(s, &kit::SliderBar::editingFinished, this, [this] {
                    gesture.clear();
                    refresh();
                });
            };
            form->addButtonRow({ }, { tr("Rest"), tr("Turn"), tr("Pull"), tr("Weights") },
                tool->mode, [this](int i) {
                    if (tool->toolManager())
                        tool->toolManager()->setCurrentTool(tool);
                    tool->setMode(RigTool::Mode(i));
                });
            auto *l = doc->currentLayer();
            const int frame = doc->currentFrame();
            if (!l || l->isEffectivelyLocked())
                form->addNote(tr("Choose an unlocked drawing layer or folder."));
            else {
                if (l->parent && l->parent->rig) {
                    QStringList items { tr("Bend with folder") };
                    for (const auto &j : l->parent->rig->joints)
                        items << j.name;
                    form->addCombo(tr("Attach"), items, l->rigidJoint + 1,
                        [this](int i) { doc->attachJoint(doc->currentLayerUid(), i - 1); });
                }
                auto drawings = l->drawingNames();
                if (drawings.size() > 1 && (l->rig || (l->parent && l->parent->rig))) {
                    auto *s = form->addSlider(tr("Drawing"), 1, drawings.size(),
                        std::max(1, int(drawings.indexOf(l->drawingNameAt(frame))) + 1), 0,
                        [](double) { });
                    connect(s, &kit::SliderBar::editingFinished, form,
                        [this, s, drawings, frame, uid = l->uid] {
                            doc->exposeDrawing(
                                uid, frame, frame, drawings.value(qRound(s->value()) - 1));
                        });
                }
                if (!l->rig || l->rig->joints.isEmpty())
                    form->addNote(
                        tr("In Rest, click the shoulder, elbow and hand. Then choose Pull."));
                else {
                    const Rig &r = *l->rig;
                    const int k = std::clamp(tool->selected, 0, int(r.joints.size()) - 1);
                    tool->selected = k;
                    QStringList names;
                    for (const auto &joint : r.joints)
                        names << joint.name;
                    form->addCheck(tr("Rig on"), r.enabled, [this](bool on) {
                        change([on](Rig &r, Joint &, int) { r.enabled = on; });
                    });
                    form->addCombo(tr("Joint"), names, k, [this](int i) { tool->select(i); });
                    const auto &j = r.joints[k];
                    if (tool->mode == RigTool::Rest) {
                        form->addNote(tr("Click to extend. Shift-click starts a new chain."));
                        auto *name = new QLineEdit(j.name);
                        name->setMaxLength(80);
                        form->addWidget(tr("Name"), name);
                        connect(
                            name, &QLineEdit::editingFinished, form, [this, name, old = j.name] {
                                auto text = name->text().trimmed();
                                if (!text.isEmpty() && old != text)
                                    change([&](Rig &, Joint &j, int) { j.name = text; });
                            });
                    }
                    if (tool->mode == RigTool::Weights) {
                        form->addNote(
                            tr("Paint this joint on the rest drawing. Alt keeps the area still."));
                        form->addSlider(tr("Size"), 1, 500, tool->brushSize(), 1,
                            [this](double v) { tool->setBrushSize(v); });
                        button(tr("Reset Weights"),
                            [this] { change([](Rig &r, Joint &, int) { r.paint.clear(); }); });
                    }
                    slider(tr("Turn"), j.low, j.high, j.angle(frame), 1,
                        [](Rig &, Joint &j, int f, double v) { j.key(f, v); });
                    button(tr("Key Pose"), [this] {
                        change([](Rig &r, Joint &, int f) {
                            for (auto &j : r.joints)
                                j.key(f, j.angle(f), j.keys.channel(Channel::ScaleX).valueAt(f));
                        });
                    });
                    if (tool->mode == RigTool::Pull) {
                        form->addSlider(tr("Links"), 1, 32, tool->links, 0,
                            [this](double v) { tool->links = qRound(v); });
                        form->addCheck(tr("Reverse bend"), tool->bend > 0,
                            [this](bool v) { tool->bend = v ? 1 : -1; });
                        form->addCheck(
                            tr("Stretch"), tool->stretch, [this](bool v) { tool->stretch = v; });
                    }
                    form->addSection(tr("Joint settings"), true);
                    slider(tr("Reach"), 1, 500, j.radius, 1,
                        [](Rig &, Joint &j, int, double v) { j.radius = v; });
                    slider(tr("Minimum"), -180, 180, j.low, 1,
                        [](Rig &, Joint &j, int, double v) { j.low = std::min(j.high, v); });
                    slider(tr("Maximum"), -180, 180, j.high, 1,
                        [](Rig &, Joint &j, int, double v) { j.high = std::max(j.low, v); });
                    slider(tr("Draw order"), -100, 100,
                        j.keys.channel(Channel::PosZ).valueAt(frame), 0,
                        [](Rig &, Joint &j, int f, double v) {
                            auto &z = j.keys.channel(Channel::PosZ);
                            if (f > 0 && !z.isAnimated())
                                z.setKey(0, 0);
                            z.setKey(f, v);
                            z.setInterpolation(f, Interpolation::Constant);
                            if (int prev = z.previousKeyFrame(f); prev >= 0)
                                z.setInterpolation(prev, Interpolation::Constant);
                        });
                    if (k > 0) {
                        auto options = names.mid(0, k);
                        options.prepend(tr("None"));
                        form->addCombo(tr("Copy turn"), options, j.copy + 1, [this](int i) {
                            change([i](Rig &, Joint &j, int) {
                                j.copy = i - 1;
                                j.look = -1;
                            });
                        });
                        form->addCombo(tr("Look at"), options, j.look + 1, [this](int i) {
                            change([i](Rig &, Joint &j, int) {
                                j.look = i - 1;
                                j.copy = -1;
                            });
                        });
                    }
                    form->addSection(tr("Pin"), true);
                    last = std::clamp(last, frame, doc->scene().frameCount - 1);
                    if (frame + 1 < doc->scene().frameCount)
                        form->addSlider(tr("Through frame"), frame + 1, doc->scene().frameCount,
                            last + 1, 0, [this](double v) { last = qRound(v) - 1; });
                    button(tr("Pin Here"), [this, k] {
                        change([&](Rig &r, Joint &, int f) {
                            auto s = r.at(f);
                            if (k < s.poses.size())
                                r.pins << WpPin { s.poses[k].b, k, tool->links, tool->bend,
                                    int(tool->stretch), f, std::max(last, f) };
                        });
                    });
                    button(tr("Remove Pins"), [this, k] {
                        change([&](Rig &r, Joint &, int) {
                            r.pins.removeIf([k](const WpPin &p) { return p.end == k; });
                        });
                    });
                    form->addSection(tr("Swing"), true);
                    form->addCheck(tr("Swing"), j.swing,
                        [this](bool on) { change([on](Rig &, Joint &j, int) { j.swing = on; }); });
                    slider(tr("Stiffness"), 0, 200, j.spring.stiffness, 1,
                        [](Rig &, Joint &j, int, double v) { j.spring.stiffness = v; });
                    slider(tr("Damping"), 0, 1, j.spring.damping, 2,
                        [](Rig &, Joint &j, int, double v) { j.spring.damping = v; });
                    slider(tr("Gravity"), -2000, 2000, j.spring.gravity, 0,
                        [](Rig &, Joint &j, int, double v) { j.spring.gravity = v; });
                    slider(tr("Wind"), -2000, 2000, j.spring.wind, 0,
                        [](Rig &, Joint &j, int, double v) { j.spring.wind = v; });
                    form->addSection(tr("Poses"), true);
                    auto *name = new QLineEdit;
                    name->setMaxLength(80);
                    name->setPlaceholderText(tr("Pose name"));
                    form->addFullWidthWidget(name);
                    button(tr("Save Pose"), [this, name] {
                        auto key = name->text().trimmed();
                        if (!key.isEmpty()) {
                            left = key;
                            change([&](Rig &r, Joint &, int f) { r.poses[key] = r.angles(f); });
                        }
                    });
                    const auto list = r.poses.keys();
                    if (!list.isEmpty()) {
                        if (!list.contains(left))
                            left = list.first();
                        if (!list.contains(right))
                            right = list.last();
                        form->addCombo(tr("From"), list, int(list.indexOf(left)),
                            [this, list](int i) { left = list.value(i); });
                        form->addCombo(tr("To"), list, int(list.indexOf(right)),
                            [this, list](int i) { right = list.value(i); });
                        form->addCheck(
                            tr("Mirror turns"), mirror, [this](bool on) { mirror = on; });
                        button(tr("Use First Pose"), [this] {
                            change([this](Rig &r, Joint &, int f) {
                                r.apply(f, r.poses.value(left), r.poses.value(left), 0, mirror);
                            });
                        });
                        slider(tr("Blend"), 0, 100, blend, 0,
                            [this](Rig &r, Joint &, int f, double v) {
                                blend = v;
                                r.apply(
                                    f, r.poses.value(left), r.poses.value(right), v / 100., mirror);
                            });
                    }
                }
            }
            form->addStretch();
            setWidget(form);
            verticalScrollBar()->setValue(top);
        }

    public:
        Panel(Document *d, RigTool *t, QWidget *parent)
            : QScrollArea(parent)
            , doc(d)
            , tool(t)
        {
            setWidgetResizable(true);
            setFrameShape(QFrame::NoFrame);
            setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
            timer.setSingleShot(true);
            connect(&timer, &QTimer::timeout, this, [this] { populate(); });
            connect(doc, &Document::currentLayerChanged, this, [this] { refresh(); });
            connect(doc, &Document::documentReset, this, [this] { refresh(); });
            connect(doc, &Document::currentFrameChanged, this, [this] { refresh(); });
            connect(doc, &Document::layerChanged, this, [this](Uid uid) {
                if (uid == doc->currentLayerUid())
                    refresh();
            });
            connect(tool, &Tool::optionsChanged, this, [this] { refresh(); });
        }
        void showEvent(QShowEvent *e) override
        {
            QScrollArea::showEvent(e);
            refresh();
        }
    };
}
QWidget *rigPanel(Document *doc, RigTool *tool, QWidget *parent)
{
    return doc && tool ? new Panel(doc, tool, parent) : new QWidget(parent);
}
WP_REGISTER_PANEL({ "rig", QT_TRANSLATE_NOOP("wp::Panels", "Character Rig"),
    Qt::RightDockWidgetArea, false, 52, "right", [](const AppContext &ctx, QWidget *parent) {
        return rigPanel(
            ctx.doc, ctx.tools ? dynamic_cast<RigTool *>(ctx.tools->tool("rig")) : nullptr, parent);
    } })
}
