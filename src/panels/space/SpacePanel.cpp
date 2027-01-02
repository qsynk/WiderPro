// The 3D panel: what is there, posing, looks, and what can be made of it.
// A page is built when what it is about changes; else its values follow.

#include "panels/PanelRegistry.h"

#include "core/Document.h"
#include "panels/space/SpaceForm.h"
#include "tools/ToolManager.h"
#include "widgets/kit/Panel.h"

#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonObject>
#include <QScrollArea>
#include <QScrollBar>
#include <QShowEvent>
#include <QTimer>
#include <QVBoxLayout>

namespace wp::space {

namespace {

    class SpacePanel : public QWidget {
    public:
        SpacePanel(const AppContext &ctx, QWidget *parent)
            : QWidget(parent)
            , m_ctx(ctx)
            , m_tool(SpaceTool::of(ctx.tools))
        {
            auto *v = new QVBoxLayout(this);
            v->setContentsMargins(0, 0, 0, 0);
            v->setSpacing(kit::px(2));
            m_tabs = new kit::Chips(this);
            m_tabs->setItems({ { "objects", tr3d("Objects"), {} }, { "pose", tr3d("Pose"), {} },
                { "shape", tr3d("Shape"), {} }, { "look", tr3d("Look"), {} } });
            m_tabs->setCurrent(QStringLiteral("objects"));
            v->addWidget(m_tabs);
            m_scroll = new QScrollArea(this);
            m_scroll->setWidgetResizable(true);
            m_scroll->setFrameShape(QFrame::NoFrame);
            m_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
            m_scroll->viewport()->setAutoFillBackground(false);
            v->addWidget(m_scroll, 1);
            m_later.setSingleShot(true);
            m_later.setInterval(0);
            connect(&m_later, &QTimer::timeout, this, [this] { refresh(); });
            connect(m_tabs, &kit::Chips::picked, this, [this](const QString &id) {
                m_tabs->setCurrent(id);
                // The tool goes with the page.
                if (m_tool && id == QLatin1String("shape"))
                    m_tool->setMode(SpaceTool::Mode::Shape);
                else if (m_tool && id == QLatin1String("pose"))
                    m_tool->setMode(SpaceTool::Mode::Pose);
                refresh();
            });
            if (m_tool)
                connect(m_tool, &Tool::optionsChanged, this, [this] {
                    if (m_tool->mode() == SpaceTool::Mode::Shape && m_tabs->current() != QLatin1String("shape"))
                        m_tabs->setCurrent(QStringLiteral("shape"));
                    if (isVisible())
                        m_later.start();
                });
            const auto later = [this] {
                if (isVisible())
                    m_later.start();
            };
            Document *doc = ctx.doc;
            connect(doc, &Document::layerChanged, this, later);
            connect(doc, &Document::layersChanged, this, later);
            connect(doc, &Document::currentLayerChanged, this, later);
            connect(doc, &Document::currentFrameChanged, this, later);
            connect(doc, &Document::documentReset, this, later);
            connect(doc, &Document::currentColorChanged, this, later);
            if (m_tool)
                connect(m_tool, &SpaceTool::sceneShownChanged, this, later);
        }

    protected:
        void showEvent(QShowEvent *event) override
        {
            QWidget::showEvent(event);
            m_later.start();
        }

    private:
        static QString tr3d(const char *text) { return QCoreApplication::translate("wp::Space", text); }

        // What the controls of a page are there for; when it is the same, only
        // their values change.
        QString signature() const
        {
            const SceneView &scene = m_tool->scene();
            const QString tab = m_tabs->current();
            QString out = tab + QString::number(m_tool->layer()) + QLatin1Char('/');
            for (const Item &i : scene.items())
                out += QStringLiteral("%1:%2:%3%4%5;").arg(i.id).arg(i.name).arg(i.parent).arg(i.visible).arg(i.locked);
            out += QLatin1Char('/') + QString::number(m_tool->chosen());
            if (tab == QLatin1String("shape")) {
                const Layer *l = m_ctx.doc->scene().findLayer(m_tool->layer());
                // Modifiers and the last step change what the page holds.
                out += QString::number(m_tool->shapedObject()) + (m_tool->lastStep() ? m_tool->lastStep()->name : QString());
                if (m_tool->shapedObject() && isSpaceLayer(l))
                    for (const QJsonValue &m : object(*m_tool->scene().space(), m_tool->chosen()).value(QLatin1String("modifiers")).toArray())
                        out += m.toObject().value(QLatin1String("kind")).toString() + (m.toObject().value(QLatin1String("on")).toBool() ? "+" : "-");
            }
            if (tab == QLatin1String("look"))
                out += lookSignature(scene);
            if (tab == QLatin1String("pose")) {
                out += m_tool->chosenBone() + QString::number(int(m_ctx.doc->scene().kind));
                // Animations that are there or run change what the page holds.
                if (const int figure = poseFigure(scene, m_tool->chosen()); figure && scene.space()) {
                    const QJsonObject o = object(*scene.space(), figure);
                    for (const QJsonValue &c : o.value(QLatin1String("clips")).toArray())
                        out += c.toObject().value(QLatin1String("name")).toString() + QLatin1Char(';');
                    const QJsonObject playing = o.value(QLatin1String("playing")).toObject();
                    out += playing.value(QLatin1String("name")).toString()
                        + (playing.value(QLatin1String("run")).isObject() ? QLatin1Char('>') : QLatin1Char('|'));
                }
            }
            return out;
        }

        void refresh()
        {
            if (!m_tool || !isVisible() || !m_ctx.canvas)
                return;
            // Not under a pen that is dragging one of the controls.
            if (QWidget *held = QWidget::mouseGrabber(); held && isAncestorOf(held) && m_form)
                return;
            const QString now = signature();
            if (m_form && now == m_shown) {
                m_form->update();
                return;
            }
            const bool samePage = m_shown.startsWith(m_tabs->current());
            const int at = m_scroll->verticalScrollBar()->value();
            m_shown = now;
            const QString tab = m_tabs->current();
            SpaceForm *form = tab == QLatin1String("pose") ? poseForm(m_ctx, *m_tool, nullptr)
                : tab == QLatin1String("look")             ? lookForm(m_ctx, *m_tool, nullptr)
                : tab == QLatin1String("shape")            ? shapeForm(m_ctx, *m_tool, nullptr)
                                                           : objectsForm(m_ctx, *m_tool, nullptr);
            form->setAutoFillBackground(false);
            if (m_form) {
                m_form->hide();
                m_form->deleteLater();
                m_scroll->takeWidget();
            }
            m_form = form;
            m_scroll->setWidget(form);
            form->show();
            if (samePage)
                m_scroll->verticalScrollBar()->setValue(at);
        }

        AppContext m_ctx;
        SpaceTool *m_tool;
        kit::Chips *m_tabs;
        QScrollArea *m_scroll;
        QPointer<SpaceForm> m_form;
        QString m_shown;
        QTimer m_later;
    };

} // namespace

} // namespace wp::space

namespace wp {
WP_REGISTER_PANEL({ "space3d", QT_TRANSLATE_NOOP("wp::Panels", "3D"), Qt::RightDockWidgetArea, false,
    25, "space", [](const AppContext &ctx, QWidget *parent) -> QWidget * {
        return new space::SpacePanel(ctx, parent);
    } })
} // namespace wp
