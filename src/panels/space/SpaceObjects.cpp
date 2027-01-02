// The first page of the 3D panel: what is in the scene, and where it stands.

#include "panels/space/SpaceForm.h"

#include "app/ActionManager.h"
#include "app/Theme.h"
#include "app/space/SpaceDoc.h"
#include "app/space/SpaceProps.h"
#include "core/Document.h"
#include "core/Scene.h"
#include "widgets/kit/Panel.h"

#include <QAction>
#include <QInputDialog>
#include <QListWidget>
#include <QMenu>
#include <QSignalBlocker>

namespace wp::space {

namespace {

    QString tr3d(const char *text) { return QCoreApplication::translate("wp::Space", text); }

    class Objects : public SpaceForm {
    public:
        Objects(const AppContext &ctx, SpaceTool &tool, QWidget *parent)
            : SpaceForm(ctx, tool, parent)
        {
            if (scene().items().isEmpty()) {
                empty();
                scenery();
                return;
            }
            list();
            place();
            drawing();
            camera();
            scenery();
        }

    private:
        void run(const char *command)
        {
            if (QAction *a = ActionManager::instance()->action(QLatin1String(command)))
                a->trigger();
        }

        void scenery()
        {
            addSection(tr3d("Scenery"), !scene().items().isEmpty());
            QVector<Button> all;
            for (const Prop &prop : props()) {
                all.push_back({ prop.name, {}, {}, [this, id = prop.id] {
                                   QString error;
                                   if (insertProp(document(), id, &error))
                                       m_tool.choose(currentObject(*scene().space()));
                                   else
                                       say(error);
                               } });
            }
            buttons(all, 3);
        }

        void keep(int id)
        {
            bool ok = false;
            const Item *item = scene().item(id);
            const QString name = QInputDialog::getText(this, tr3d("Keep Object"), tr3d("Name"), QLineEdit::Normal,
                item ? item->name : QString(), &ok);
            if (!ok || name.trimmed().isEmpty())
                return;
            QString error;
            say(saveObject(document(), id, name, &error) ? tr3d("Kept under Scenery for all projects.") : error);
        }

        void drawing()
        {
            addSection(tr3d("Draw over it"));
            buttons({ { tr3d("Turn into drawing"), "space/draw", tr3d("Lines, colours and shade as layers you can edit"),
                          [this] { run("insert.3d.draw"); } },
                        { tr3d("Perspective guides"), "space/guides", tr3d("Vanishing points that agree with this view"),
                            [this] { run("insert.3d.guides"); } },
                        { tr3d("Paint onto model"), "space/draw", tr3d("What you drew over the model becomes its texture"),
                            [this] { run("insert.3d.paint"); } },
                        { tr3d("Export 3D model..."), "space/file", tr3d("GLB or OBJ with textures and bones, for other programs"),
                            [this] { run("insert.3d.export"); } } },
                1);
        }

        // In an animation the view can move: a walk is two keyed views.
        void camera()
        {
            if (document().scene().kind != ProjectKind::Animation)
                return;
            addSection(tr3d("Camera"));
            buttons({ { tr3d("Key this view"), "space/key",
                          tr3d("Keeps the view at this frame; turn or walk at another frame and key it too"),
                          [this] { keyCamera(document(), m_tool.layer()); } },
                        { tr3d("Turntable"), {}, tr3d("Once round what is seen, over the whole animation"),
                            [this] { turntable(document(), m_tool.layer()); } } },
                1);
        }

        void empty()
        {
            addNote(tr3d("Nothing is here yet. Add something to draw over."));
            buttons({ { tr3d("Mannequin"), "space/figure", {}, [this] { run("insert.3d.mannequin"); } },
                        { tr3d("Hand"), "space/hand", {}, [this] { run("insert.3d.hand"); } },
                        { tr3d("Cube"), "space/cube", {}, [this] { run("insert.3d.cube"); } },
                        { tr3d("Floor"), "space/floor", {}, [this] { run("insert.3d.plane"); } },
                        { tr3d("Pull drawing"), "space/draw", tr3d("The closed shapes of the drawing layer, pulled into depth"),
                            [this] { run("insert.3d.pull"); } },
                        { tr3d("Turn drawing"), "space/draw", tr3d("The drawing turned round its upright middle: a vase, a cup, a lamp"),
                            [this] { run("insert.3d.turned"); } },
                        { tr3d("3D text"), "space/text", {}, [this] { run("insert.3d.text"); } },
                        { tr3d("Model file"), "space/file", {}, [this] { run("insert.3d.file"); } } });
        }

        QVector<int> ordered(QVector<int> &depth) const
        {
            QVector<int> out;
            const auto add = [&](const auto &self, int parent, int deep) -> void {
                for (const Item &i : scene().items())
                    if (i.parent == parent && deep < 32) {
                        out << i.id;
                        depth << deep;
                        self(self, i.id, deep + 1);
                    }
            };
            add(add, 0, 0);
            return out;
        }

        QString line(const char *verb, int id) const { return QStringLiteral("obj %1 %2").arg(QLatin1String(verb)).arg(id); }

        void menu(int id, const QPoint &global)
        {
            const Item *item = scene().item(id);
            if (!item)
                return;
            const bool visible = item->visible, locked = item->locked;
            const int parent = item->parent;
            QMenu menu(this);
            menu.addAction(tr3d("Rename"), this, [this] {
                if (QListWidgetItem *i = m_list->currentItem())
                    m_list->editItem(i);
            });
            menu.addAction(tr3d("Duplicate"), this, [this, id] { duplicate(id); });
            menu.addAction(tr3d("Delete"), this, [this, id] { act(line("-", id), tr3d("Delete Object")); });
            menu.addSeparator();
            menu.addAction(visible ? tr3d("Hide") : tr3d("Show"), this, [this, id, visible] {
                act(line(visible ? "hide" : "show", id), tr3d("Show or Hide Object"));
            });
            menu.addAction(locked ? tr3d("Unlock") : tr3d("Lock"), this, [this, id, locked] {
                act(line(locked ? "unlock" : "lock", id), tr3d("Lock Object"));
            });
            menu.addSeparator();
            menu.addAction(tr3d("Keep for other projects..."), this, [this, id] { keep(id); });
            menu.addAction(tr3d("Put on the floor"), this, [this, id] { act(line("ground", id), tr3d("Put on the Floor")); });
            menu.addAction(tr3d("Show in the picture"), this, [this, id] {
                m_tool.choose(id);
                m_tool.frameChosen();
            });
            QMenu *hang = menu.addMenu(tr3d("Moves with"));
            QAction *none = hang->addAction(tr3d("Nothing"), this, [this, id] {
                act(QStringLiteral("obj parent %1 0").arg(id), tr3d("Parent Object"));
            });
            none->setCheckable(true);
            none->setChecked(parent == 0);
            for (const Item &other : scene().items()) {
                if (other.id == id)
                    continue;
                QAction *a = hang->addAction(other.name, this, [this, id, to = other.id] {
                    act(QStringLiteral("obj parent %1 %2").arg(id).arg(to), tr3d("Parent Object"));
                });
                a->setCheckable(true);
                a->setChecked(parent == other.id);
            }
            menu.exec(global);
        }

        void duplicate(int id)
        {
            const Item *item = scene().item(id);
            if (!item)
                return;
            const double width = item->boxed ? item->high[0] - item->low[0] : 0.5;
            const Vec pos = item->pos + Vec { width + 0.15, 0, 0 };
            if (act(QStringLiteral("obj dup %1 pos=%2").arg(id).arg(commas(pos)), tr3d("Duplicate Object")))
                m_tool.choose(currentObject(*scene().space()));
        }

        void list()
        {
            m_list = new QListWidget(this);
            kit::makeFlat(m_list);
            m_list->setItemDelegate(new kit::RowDelegate(m_list));
            m_list->setContextMenuPolicy(Qt::CustomContextMenu);
            m_list->setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed);
            m_list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
            QVector<int> depth;
            const QVector<int> ids = ordered(depth);
            for (int i = 0; i < ids.size(); ++i) {
                const Item *item = scene().item(ids[i]);
                auto *row = new QListWidgetItem(
                    QString(depth[i] * 3, QLatin1Char(' ')) + item->name, m_list);
                row->setData(Qt::UserRole, item->id);
                row->setIcon(icon(item->figure ? "space/figure" : item->mesh ? "space/cube" : "space/add"));
                row->setData(kit::RowDelegate::NoteRole,
                    !item->visible ? tr3d("hidden") : item->locked ? tr3d("locked") : QString());
                row->setFlags(row->flags() | Qt::ItemIsEditable);
            }
            m_list->setFixedHeight(std::min<int>(8, int(ids.size())) * kit::rowHeight() + kit::px(6));
            addFullWidthWidget(m_list);
            connect(m_list, &QListWidget::currentItemChanged, this, [this](QListWidgetItem *row) {
                if (row)
                    m_tool.choose(row->data(Qt::UserRole).toInt());
            });
            connect(m_list, &QListWidget::itemChanged, this, [this](QListWidgetItem *row) {
                const QString name = row->text().trimmed();
                if (!name.isEmpty())
                    act(QStringLiteral("obj name %1 %2").arg(row->data(Qt::UserRole).toInt()).arg(quoted(name)),
                        tr3d("Rename Object"));
            });
            connect(m_list, &QListWidget::customContextMenuRequested, this, [this](const QPoint &at) {
                if (QListWidgetItem *row = m_list->itemAt(at))
                    menu(row->data(Qt::UserRole).toInt(), m_list->viewport()->mapToGlobal(at));
            });
            onUpdate([this] {
                const QSignalBlocker block(m_list);
                for (int i = 0; i < m_list->count(); ++i)
                    if (m_list->item(i)->data(Qt::UserRole).toInt() == m_tool.chosen()) {
                        m_list->setCurrentRow(i);
                        return;
                    }
                m_list->setCurrentRow(-1);
                m_list->clearSelection();
            });
        }

        const Item *chosen() const { return scene().item(m_tool.chosen()); }

        void place()
        {
            if (!chosen()) {
                addNote(tr3d("Click an object to change it."));
                return;
            }
            const int id = m_tool.chosen();
            buttons({ { tr3d("Duplicate"), {}, {}, [this, id] { duplicate(id); } },
                        { tr3d("Delete"), {}, {}, [this, id] { act(line("-", id), tr3d("Delete Object")); } },
                        { tr3d("To floor"), {}, {}, [this, id] { act(line("ground", id), tr3d("Put on the Floor")); } } },
                3);
            const auto value = [this, id](int what, int axis) {
                const Item *i = scene().item(id);
                return !i ? 0.0 : what == 0 ? i->pos[axis] : i->rot[axis];
            };
            const auto write = [this, id](int what, int axis, double v) {
                const Item *i = scene().item(id);
                if (!i)
                    return QString();
                Vec now = what == 0 ? i->pos : i->rot;
                now[axis] = v;
                return QStringLiteral("xf %1 %2=%3").arg(id).arg(what == 0 ? "pos" : "rot", commas(now));
            };
            addSection(tr3d("Place"), true);
            const QString names[3] = { tr3d("Right"), tr3d("Up"), tr3d("Forward") };
            for (int axis = 0; axis < 3; ++axis)
                number(names[axis], -5, 5, 2, [value, axis] { return value(0, axis); },
                    [write, axis](double v) { return write(0, axis, v); }, tr3d(" m"));
            const QString turns[3] = { tr3d("Tip"), tr3d("Turn"), tr3d("Roll") };
            for (int axis = 0; axis < 3; ++axis)
                number(turns[axis], -180, 180, 0, [value, axis] { return value(1, axis); },
                    [write, axis](double v) { return write(1, axis, v); }, QStringLiteral("°"));
            number(
                tr3d("Size"), 0.05, 5, 2,
                [this, id] {
                    const Item *i = scene().item(id);
                    return i ? i->scl[1] : 1.0;
                },
                [this, id](double v) {
                    const Item *i = scene().item(id);
                    if (!i || std::abs(i->scl[1]) < 1e-9)
                        return QString();
                    return QStringLiteral("xf %1 scl=%2").arg(id).arg(commas(i->scl * (v / i->scl[1])));
                },
                QStringLiteral("×"));
        }

        QListWidget *m_list = nullptr;
    };

} // namespace

SpaceForm *objectsForm(const AppContext &ctx, SpaceTool &tool, QWidget *parent)
{
    auto *form = new Objects(ctx, tool, parent);
    form->addStretch();
    form->update();
    return form;
}

} // namespace wp::space
