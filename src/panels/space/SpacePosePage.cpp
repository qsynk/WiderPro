// The pose page of the 3D panel: ready poses with pictures, the chosen joint,
// hands and fingers, keys, and the proportions of the mannequin.

#include "panels/space/SpaceForm.h"

#include "app/ActionManager.h"
#include "app/space/SpacePoses.h"
#include "core/Document.h"
#include "core/Scene.h"
#include "render/Space3D.h"
#include "widgets/kit/Panel.h"

#include <QAction>
#include <QHash>
#include <QInputDialog>
#include <QJsonObject>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QPainter>
#include <QTimer>

#include <algorithm>
#include <cmath>

namespace wp::space {

namespace {

    QString tr3d(const char *text) { return QCoreApplication::translate("wp::Space", text); }

    // A small picture of the usual mannequin in a pose.
    QPixmap poseThumbnail(const QString &id, const QSize &size, double dpr)
    {
        static QHash<QString, QPixmap> known;
        const QString key = QStringLiteral("%1/%2/%3").arg(id).arg(size.width()).arg(dpr);
        const bool own = id.startsWith(QLatin1String("own:"));
        if (!own && known.contains(key))
            return known.value(key);
        static std::shared_ptr<Scene3D> doll;
        static int figure = 0;
        if (!doll) {
            doll = Scene3D::create();
            doll->apply(QStringLiteral("obj + mannequin"));
            figure = currentObject(*doll);
        }
        auto posed = doll->edited(poseScript(*doll, figure, id));
        if (!posed)
            return {};
        const QSize pixels = size * dpr;
        // Drawn larger and cut to what is there, so that it fills the tile.
        const QSize large = pixels * 2;
        const double azimuth = 30, elevation = 8;
        posed->apply(QStringLiteral("cam lens=60"));
        posed->apply(framingScript(*posed, large, 0, &azimuth, &elevation));
        WpSpaceView view = frameView(large);
        view.line_scale = large.height() / 330.0;
        const QImage whole = renderSpace3D(*posed, view);
        int left = whole.width(), top = whole.height(), right = 0, bottom = 0;
        for (int y = 0; y < whole.height(); ++y) {
            const QRgb *row = reinterpret_cast<const QRgb *>(whole.constScanLine(y));
            for (int x = 0; x < whole.width(); ++x)
                if (qAlpha(row[x]) > 20) {
                    left = std::min(left, x);
                    right = std::max(right, x);
                    top = std::min(top, y);
                    bottom = std::max(bottom, y);
                }
        }
        if (right < left)
            return {};
        const QImage cut = whole.copy(left, top, right - left + 1, bottom - top + 1)
                               .scaled(pixels, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        QImage tile(pixels, QImage::Format_ARGB32_Premultiplied);
        tile.fill(Qt::transparent);
        QPainter(&tile).drawImage((pixels.width() - cut.width()) / 2, pixels.height() - cut.height(), cut);
        QPixmap out = QPixmap::fromImage(tile);
        out.setDevicePixelRatio(dpr);
        known.insert(key, out);
        return out;
    }

    class PosePage : public SpaceForm {
    public:
        PosePage(const AppContext &ctx, SpaceTool &tool, QWidget *parent)
            : SpaceForm(ctx, tool, parent)
        {
            m_figure = poseFigure(scene(), tool.chosen());
            if (!m_figure) {
                addNote(tr3d("There is no figure to pose."));
                buttons({ { tr3d("Mannequin"), "space/figure", {}, [] {
                                if (QAction *a = ActionManager::instance()->action("insert.3d.mannequin"))
                                    a->trigger();
                            } } },
                    1);
                return;
            }
            library();
            keys();
            joint();
            hands();
            body();
        }

    private:
        void library()
        {
            m_poses = new QListWidget(this);
            m_poses->setViewMode(QListView::IconMode);
            m_poses->setMovement(QListView::Static);
            m_poses->setResizeMode(QListView::Adjust);
            m_poses->setSelectionMode(QAbstractItemView::NoSelection);
            m_poses->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
            m_poses->setFrameShape(QFrame::NoFrame);
            m_poses->setWordWrap(true);
            m_poses->setContextMenuPolicy(Qt::CustomContextMenu);
            const QSize picture(kit::px(70), kit::px(94));
            m_poses->setIconSize(picture);
            m_poses->setGridSize(picture + QSize(kit::px(12), kit::px(22)));
            for (const Pose &pose : poses()) {
                auto *item = new QListWidgetItem(pose.name, m_poses);
                item->setData(Qt::UserRole, pose.id);
                item->setToolTip(pose.name);
                item->setTextAlignment(Qt::AlignHCenter);
            }
            m_poses->setFixedHeight(m_poses->gridSize().height() * 4 + kit::px(8));
            addFullWidthWidget(m_poses);
            connect(m_poses, &QListWidget::itemClicked, this, [this](QListWidgetItem *item) {
                const QString id = item->data(Qt::UserRole).toString();
                act(poseScript(*scene().space(), m_figure, id), tr3d("Pose: %1").arg(item->text()));
            });
            connect(m_poses, &QListWidget::customContextMenuRequested, this, [this](const QPoint &at) {
                QListWidgetItem *item = m_poses->itemAt(at);
                if (!item || !item->data(Qt::UserRole).toString().startsWith(QLatin1String("own:")))
                    return;
                QMenu menu(this);
                menu.addAction(tr3d("Delete this pose"), this, [this, item] {
                    removePose(item->data(Qt::UserRole).toString());
                    delete item;
                });
                menu.exec(m_poses->viewport()->mapToGlobal(at));
            });
            // One picture at a time, so that the panel never stands still.
            auto *timer = new QTimer(m_poses);
            connect(timer, &QTimer::timeout, this, [this, timer, picture] {
                for (int i = 0; i < m_poses->count(); ++i) {
                    QListWidgetItem *item = m_poses->item(i);
                    if (!item->icon().isNull())
                        continue;
                    item->setIcon(QIcon(poseThumbnail(
                        item->data(Qt::UserRole).toString(), picture, devicePixelRatioF())));
                    return;
                }
                timer->stop();
            });
            timer->start(0);

            buttons({ { tr3d("Mirror"), {}, tr3d("Swap left and right"),
                          [this] { act(QStringLiteral("pose %1 mirror\nobj ground %1").arg(m_figure), tr3d("Mirror Pose")); } },
                        { tr3d("Reset"), {}, tr3d("Arms out, as the figure was made"),
                            [this] { act(QStringLiteral("pose %1 reset\nobj ground %1").arg(m_figure), tr3d("Reset Pose")); } },
                        { tr3d("Save..."), {}, tr3d("Keep this pose for all projects"), [this] { keep(); } } },
                3);
        }

        void keep()
        {
            bool ok = false;
            const QString name = QInputDialog::getText(
                this, tr3d("Save Pose"), tr3d("Name"), QLineEdit::Normal, {}, &ok);
            if (!ok || name.trimmed().isEmpty())
                return;
            if (!savePose(*scene().space(), m_figure, name)) {
                say(tr3d("The pose could not be saved."));
                return;
            }
            say(tr3d("Pose saved."));
            for (const Pose &pose : poses()) {
                if (!pose.own || pose.name.compare(name.simplified(), Qt::CaseInsensitive) != 0)
                    continue;
                auto *item = new QListWidgetItem(pose.name, m_poses);
                item->setData(Qt::UserRole, pose.id);
                item->setTextAlignment(Qt::AlignHCenter);
                item->setIcon(QIcon(poseThumbnail(pose.id, m_poses->iconSize(), devicePixelRatioF())));
            }
        }

        void keys()
        {
            if (document().scene().kind != ProjectKind::Animation)
                return;
            buttons({ { tr3d("Key pose"), "space/key", tr3d("Keeps this pose at this frame; poses in between are made for you"),
                          [this] { keyObject(document(), m_tool.layer(), m_figure); } },
                { tr3d("Remove key"), {}, {}, [this] {
                     if (!removeKeys(document(), m_tool.layer(), m_figure))
                         say(tr3d("There is no key at this frame."));
                 } } });
            QLabel *note = addNote(QString());
            onUpdate([this, note] {
                const Layer *l = document().scene().findLayer(m_tool.layer());
                note->setText(l && hasKeys(*l, *scene().space(), m_figure)
                        ? tr3d("Posing at another frame makes a key there.")
                        : tr3d("Key a pose, go to a later frame and pose again."));
            });
        }

        void joint()
        {
            const QString bone = m_tool.chosenBone();
            const Joint *j = scene().joint(m_figure, bone);
            if (!j)
                return;
            const QString human = j->human;
            QString title = human.isEmpty() ? j->name : human;
            static const std::pair<const char *, const char *> names[] = {
                { "hips", QT_TRANSLATE_NOOP("wp::Space", "Hips") }, { "chest", QT_TRANSLATE_NOOP("wp::Space", "Chest") },
                { "head", QT_TRANSLATE_NOOP("wp::Space", "Head") },
                { "leftUpperArm", QT_TRANSLATE_NOOP("wp::Space", "Left shoulder") },
                { "rightUpperArm", QT_TRANSLATE_NOOP("wp::Space", "Right shoulder") },
                { "leftLowerArm", QT_TRANSLATE_NOOP("wp::Space", "Left elbow") },
                { "rightLowerArm", QT_TRANSLATE_NOOP("wp::Space", "Right elbow") },
                { "leftHand", QT_TRANSLATE_NOOP("wp::Space", "Left wrist") },
                { "rightHand", QT_TRANSLATE_NOOP("wp::Space", "Right wrist") },
                { "leftLowerLeg", QT_TRANSLATE_NOOP("wp::Space", "Left knee") },
                { "rightLowerLeg", QT_TRANSLATE_NOOP("wp::Space", "Right knee") },
                { "leftFoot", QT_TRANSLATE_NOOP("wp::Space", "Left ankle") },
                { "rightFoot", QT_TRANSLATE_NOOP("wp::Space", "Right ankle") } };
            for (const auto &[key, shown] : names)
                if (human == QLatin1String(key))
                    title = tr3d(shown);
            addSection(title);
            // The rest pose has the arms out to the sides, so the three turns
            // mean something else on arms, legs and the trunk.
            QStringList labels { tr3d("Nod"), tr3d("Turn"), tr3d("Tilt") };
            if (human.contains(QLatin1String("Arm")) || human.contains(QLatin1String("Hand")))
                labels = { tr3d("Twist"), tr3d("Forward and back"), tr3d("Up and down") };
            else if (human.contains(QLatin1String("Leg")) || human.contains(QLatin1String("Foot")))
                labels = { tr3d("Forward and back"), tr3d("Twist"), tr3d("Sideways") };
            const QString name = j->name;
            const auto pose = [this, name] {
                const Joint *now = scene().joint(m_figure, name);
                return now ? now->pose : Vec {};
            };
            for (int axis = 0; axis < 3; ++axis)
                number(labels[axis], -180, 180, 0, [pose, axis] { return pose()[axis]; },
                    [this, pose, axis, name](double v) {
                        Vec now = pose();
                        now[axis] = v;
                        return QStringLiteral("pose %1 %2 %3").arg(m_figure).arg(quoted(name), words(now));
                    },
                    QStringLiteral("°"));
            buttons({ { tr3d("Straighten"), {}, {}, [this, name] {
                            act(QStringLiteral("pose %1 reset %2").arg(m_figure).arg(quoted(name)), tr3d("Straighten Joint"));
                        } } },
                1);
        }

        bool hasFingers() const
        {
            for (const QJsonValue &b : bones(*scene().space(), m_figure))
                if (b.toObject().value(QLatin1String("human")).toString().contains(QLatin1String("IndexProximal")))
                    return true;
            return false;
        }

        // How far a finger is bent, read back from its first bone.
        double curl(const QString &side, const QString &finger) const
        {
            const QString human = side + finger + QStringLiteral("Proximal");
            for (const QJsonValue &v : bones(*scene().space(), m_figure)) {
                const QJsonObject b = v.toObject();
                if (b.value(QLatin1String("human")).toString() != human)
                    continue;
                const Vec turn = vecOf(b.value(QLatin1String("pose")));
                const bool thumb = finger == QLatin1String("Thumb");
                const double sign = side == QLatin1String("left") ? 1 : -1;
                return thumb ? turn[1] * sign / 45.0 : -turn[2] * sign / 88.0;
            }
            return 0;
        }

        void hands()
        {
            if (!hasFingers())
                return;
            static int side = 2; // Left, right, both: as one left it
            addSection(tr3d("Hands"), true);
            addButtonRow(tr3d("Which"), { tr3d("Left"), tr3d("Right"), tr3d("Both") }, side,
                [this](int i) {
                    side = i;
                    update();
                });
            const auto sides = [] {
                return side == 0 ? QStringList { "L" } : side == 1 ? QStringList { "R" } : QStringList { "L", "R" };
            };
            const auto shape = [this, sides](const char *name, const QString &text) {
                QString script;
                for (const QString &s : sides())
                    script += QStringLiteral("hand %1 %2 %3\n").arg(m_figure).arg(s, QLatin1String(name));
                act(script, tr3d("Hand: %1").arg(text));
            };
            const std::pair<const char *, QString> shapes[] = { { "open", tr3d("Open") }, { "relax", tr3d("Relaxed") },
                { "fist", tr3d("Fist") }, { "point", tr3d("Point") }, { "peace", tr3d("Two up") }, { "grip", tr3d("Grip") },
                { "thumb", tr3d("Thumb up") } };
            QVector<Button> list;
            for (const auto &[name, text] : shapes)
                list.push_back({ text, {}, {}, [shape, name = name, text = text] { shape(name, text); } });
            buttons(list, 3);
            const char *const fingers[5] = { "Thumb", "Index", "Middle", "Ring", "Little" };
            const QString labels[5] = { tr3d("Thumb"), tr3d("First finger"), tr3d("Middle finger"), tr3d("Ring finger"), tr3d("Little finger") };
            for (int i = 0; i < 5; ++i) {
                const QString finger = QLatin1String(fingers[i]);
                number(labels[i], 0, 100, 0,
                    [this, finger] { return std::clamp(curl(side == 1 ? "right" : "left", finger) * 100, 0.0, 100.0); },
                    [this, sides, finger](double v) {
                        QString script;
                        for (const QString &s : sides())
                            script += QStringLiteral("finger %1 %2 %3 %4\n").arg(m_figure).arg(s, finger.toLower()).arg(v / 100);
                        return script;
                    },
                    QStringLiteral("%"));
            }
        }

        void body()
        {
            const auto measures = [this] {
                return object(*scene().space(), m_figure).value(QLatin1String("figure")).toObject();
            };
            if (measures().isEmpty())
                return;
            addSection(tr3d("Body"), true);
            const auto remake = [this](const QString &settings) {
                return QStringLiteral("figure %1 %2\nobj ground %1").arg(m_figure).arg(settings);
            };
            const std::pair<QString, const char *> kinds[] = {
                { tr3d("Adult"), "height=1.7 heads=7.5 shoulders=1 waist=1 hips=1 arms=1 legs=1 thick=1 head=1" },
                { tr3d("Heroic"), "height=1.85 heads=8.5 shoulders=1.25 waist=0.85 hips=0.95 arms=1.05 legs=1.1 thick=1.15 head=1" },
                { tr3d("Child"), "height=1.15 heads=5 shoulders=0.9 waist=1.1 hips=0.95 arms=0.95 legs=0.92 thick=1 head=1.05" },
                { tr3d("Small and round"), "height=0.9 heads=3 shoulders=0.85 waist=1.3 hips=1.05 arms=0.9 legs=0.8 thick=1.5 head=1.1" } };
            QVector<Button> list;
            for (const auto &[text, settings] : kinds)
                list.push_back({ text, {}, {}, [this, remake, text = text, settings = settings] {
                                    act(remake(QLatin1String(settings)), tr3d("Body: %1").arg(text));
                                } });
            buttons(list, 2);
            struct Measure {
                const char *key;
                QString label;
                double low, high;
                int decimals;
            };
            const Measure all[] = { { "height", tr3d("Height"), 0.5, 2.5, 2 }, { "heads", tr3d("Heads tall"), 2, 9, 1 },
                { "head", tr3d("Head"), 0.6, 1.6, 2 }, { "shoulders", tr3d("Shoulders"), 0.5, 1.8, 2 },
                { "waist", tr3d("Waist"), 0.5, 1.8, 2 }, { "hips", tr3d("Hips"), 0.5, 1.8, 2 }, { "arms", tr3d("Arms"), 0.6, 1.4, 2 },
                { "legs", tr3d("Legs"), 0.7, 1.25, 2 }, { "thick", tr3d("Thickness"), 0.5, 1.8, 2 } };
            for (const Measure &m : all) {
                const QString key = QLatin1String(m.key);
                number(m.label, m.low, m.high, m.decimals, [measures, key] { return measures().value(key).toDouble(); },
                    [remake, key](double v) { return remake(QStringLiteral("%1=%2").arg(key).arg(v)); });
            }
        }

        int m_figure = 0;
        QListWidget *m_poses = nullptr;
    };

} // namespace

SpaceForm *poseForm(const AppContext &ctx, SpaceTool &tool, QWidget *parent)
{
    auto *form = new PosePage(ctx, tool, parent);
    form->addStretch();
    form->update();
    return form;
}

} // namespace wp::space
