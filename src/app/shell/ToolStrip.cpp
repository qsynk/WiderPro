#include "tools/ModifierKeys.h"
#include "app/shell/ToolStrip.h"

#include "app/Preferences.h"
#include "app/Theme.h"
#include "app/shell/BarCustomiser.h"
#include "app/shell/RailWidgets.h"
#include "core/Document.h"
#include "core/Scene.h"
#include "tools/ToolManager.h"
#include "widgets/kit/Kit.h"
#include "widgets/kit/Tips.h"

#include <QAction>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QScrollArea>
#include <QScrollBar>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>

namespace wp {

namespace {
    constexpr int kCardWidth = 270;

    // Tools whose work is easier to see than to say.
    QString tipPicture(const QString &toolId)
    {
        static const QHash<QString, QString> pictures { { "paint", "fill" }, { "magicwand", "wand" },
            { "liquify", "liquify" }, { "contour-editor", "contour" }, { "cutter", "cutter" },
            { "adjust-line-width", "width" }, { "smooth-editor", "smooth" }, { "close-gap", "close-gap" },
            { "perspective", "perspective" } };
        return pictures.value(toolId);
    }
}

// ---- ToolOptionsView ---------------------------------------------------------------

ToolOptionsView::ToolOptionsView(ToolManager *tools, QWidget *parent)
    : QWidget(parent)
    , m_tools(tools)
    , m_scroll(new QScrollArea(this))
{
    auto *v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);
    m_scroll->setWidgetResizable(true);
    m_scroll->setFrameShape(QFrame::NoFrame);
    m_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_scroll->viewport()->setAutoFillBackground(false);
    v->addWidget(m_scroll, 1);
    connect(m_tools, &ToolManager::currentToolChanged, this, &ToolOptionsView::setTool);
    setTool(m_tools->currentTool());
}

void ToolOptionsView::setSiblings(const QStringList &toolIds)
{
    if (toolIds == m_siblings)
        return;
    m_siblings = toolIds;
    rebuild();
}

void ToolOptionsView::setMaximumContentHeight(int height)
{
    m_maxHeight = height;
    updateGeometry();
}

QSize ToolOptionsView::sizeHint() const
{
    const int width = kit::px(kCardWidth);
    int h = m_head ? m_head->sizeHint().height() : 0;
    if (QWidget *w = m_scroll->widget()) {
        const int content = w->hasHeightForWidth() ? w->heightForWidth(width) : w->sizeHint().height();
        h += content;
    }
    return QSize(width, m_maxHeight > 0 ? std::min(h, m_maxHeight) : h);
}

void ToolOptionsView::setTool(Tool *tool)
{
    disconnect(m_changed);
    m_tool = tool;
    if (tool)
        m_changed = connect(tool, &Tool::optionsChanged, this, &ToolOptionsView::scheduleRebuild);
    rebuild();
}

void ToolOptionsView::scheduleRebuild()
{
    // Later: a control in here may be what made the change.
    if (m_pending)
        return;
    m_pending = true;
    QTimer::singleShot(0, this, [this]() {
        // Not under the pointer while it drags a slider in here.
        if (QWidget *grab = QWidget::mouseGrabber(); grab && isAncestorOf(grab)) {
            m_pending = false;
            QTimer::singleShot(120, this, &ToolOptionsView::scheduleRebuild);
            return;
        }
        m_pending = false;
        rebuild();
    });
}

void ToolOptionsView::rebuild()
{
    const int scrolled = m_scroll->verticalScrollBar()->value();
    if (m_head) {
        m_head->hide();
        m_head->deleteLater();
        m_head = nullptr;
    }
    Tool *tool = m_tool;
    QStringList names;
    QVector<QIcon> icons;
    QStringList ids;
    for (const QString &id : m_siblings)
        if (Tool *t = m_tools->tool(id)) {
            ids << id;
            names << t->name();
            icons << icon(t->iconName());
        }
    if (tool) {
        m_head = new QWidget(this);
        auto *v = new QVBoxLayout(m_head);
        v->setContentsMargins(6, 6, 6, 0);
        v->setSpacing(2);
        if (ids.size() > 1 && ids.contains(tool->id())) {
            // Families are icon rows: nine names would not fit.
            const int kPerRow = ids.size() > 7 ? (int(ids.size()) + 1) / 2 : 7; // Even rows
            for (int from = 0; from < ids.size(); from += kPerRow) {
                auto *row = new kit::PillRow(m_head);
                row->setItems(names.mid(from, kPerRow), icons.mid(from, kPerRow));
                row->setIconsOnly(ids.size() > 3);
                row->setCurrent(int(ids.mid(from, kPerRow).indexOf(tool->id())));
                connect(row, &kit::PillRow::picked, this, [this, ids, from](int i) {
                    const QString id = ids.value(from + i);
                    QTimer::singleShot(0, this, [this, id]() { m_tools->setCurrentTool(id); });
                });
                v->addWidget(row);
            }
        }
        auto *title = new QLabel(tool->name(), m_head);
        QFont f = title->font();
        f.setWeight(QFont::DemiBold);
        title->setFont(f);
        title->setContentsMargins(kit::px(8), 3, kit::px(8), 0);
        title->setToolTip(tool->description());
        v->addWidget(title);
        static_cast<QVBoxLayout *>(layout())->insertWidget(0, m_head);
        m_head->show();
    }
    QWidget *content = tool ? tool->createOptionsWidget(nullptr) : nullptr;
    modkeys::addOptions(tool, content);
    if (!content) {
        auto *l = new QLabel(tool ? tool->description() : QString());
        l->setProperty("dim", true);
        l->setWordWrap(true);
        l->setAlignment(Qt::AlignLeft | Qt::AlignTop);
        l->setContentsMargins(kit::px(14), 6, kit::px(14), 12);
        content = l;
    }
    content->setAutoFillBackground(false);
    if (QWidget *old = m_scroll->takeWidget())
        old->deleteLater();
    m_scroll->setWidget(content);
    m_scroll->verticalScrollBar()->setValue(scrolled);
    // Unfolding a section changes the height, which the scroll area hides.
    for (kit::Section *section : content->findChildren<kit::Section *>())
        connect(section, &kit::Section::foldedChanged, this, [this]() {
            updateGeometry();
            emit contentChanged();
        }, Qt::QueuedConnection);
    updateGeometry();
    emit contentChanged();
}

// ---- ToolStrip ---------------------------------------------------------------------

QVector<ToolSlot> ToolStrip::defaultSlots()
{
    return {
        { "move", { "transform", "layer-picker", "drawing-pivot" } },
        { "camera", { "camera" } },
        { "rig", { "rig" } },
        { "select", { "select", "selectionpen", "magneticlasso", "magicwand", "colourgamut" } },
        { "eraser", { "eraser" } },
        { "brush", { "brush", "pencil", "stroke", "clonestamp" } },
        { "fill",
            { "paint", "paint-unpainted", "repaint", "unpaint", "speedfill", "gradient",
                "colorize-mask", "close-gap" } },
        { "shapes", { "line", "curve", "rectangle", "ellipse", "polygon", "polyline", "focuslines",
            "speedlines" } },
        { "dropper", { "dropper" } },
        { "warp", { "liquify", "mesh-transform", "puppet-warp", "perspective" } },
        { "lines", { "contour-editor", "adjust-line-width", "smooth-editor", "cutter", "redraw", "inbetween" } },
        { "ruler", { "guide", "ruler-pen" } },
        { "text", { "text", "annotate" } },
        { "balloon", { "balloon" } },
        { "panel", { "panel" } },
        { "space", { "space" } },
        { "view", { "hand", "zoom", "rotate-view", "scrub" } },
    };
}

ToolStrip::ToolStrip(Document *doc, ToolManager *tools, QWidget *parent)
    : QWidget(parent)
    , m_doc(doc)
    , m_tools(tools)
    , m_slots(defaultSlots())
    , m_layout(new QVBoxLayout(this))
{
    m_layout->setContentsMargins(3, 4, 3, 4);
    m_layout->setSpacing(1);
    // A tool nobody put into a family still gets a place.
    for (Tool *t : m_tools->tools())
        if (!slotOf(t->id()))
            m_slots.push_back({ t->id(), { t->id() } });
    Preferences *prefs = Preferences::instance();
    for (const ToolSlot &s : std::as_const(m_slots)) {
        QString shown = prefs->value(QStringLiteral("interface/strip/") + s.id).toString();
        if (!s.tools.contains(shown) || !m_tools->tool(shown))
            shown = *std::find_if(s.tools.begin(), s.tools.end() - 1,
                [this](const QString &id) { return m_tools->tool(id) != nullptr; });
        m_shown.insert(s.id, shown);
    }
    rebuild();
    connect(m_tools, &ToolManager::currentToolChanged, this, &ToolStrip::followTool);
    connect(ThemeNotifier::instance(), &ThemeNotifier::themeChanged, this, [this]() {
        for (const ToolSlot &s : std::as_const(m_slots))
            updateButton(s.id);
    });
    connect(kit::KitNotifier::instance(), &kit::KitNotifier::metricsChanged, this,
        &QWidget::updateGeometry);
    connect(m_doc, &Document::projectKindChanged, this, &ToolStrip::followKind);
    followTool(m_tools->currentTool());
    followKind();
}

QStringList ToolStrip::offered(const ToolSlot &slot) const
{
    QStringList tools = slot.tools;
    // Stepping through frames is for what has frames.
    if (m_doc->scene().kind != ProjectKind::Animation)
        tools.removeAll(QStringLiteral("scrub"));
    return tools;
}

void ToolStrip::followKind()
{
    for (const ToolSlot &s : std::as_const(m_slots)) {
        const QStringList tools = offered(s);
        if (!tools.isEmpty() && !tools.contains(m_shown.value(s.id))) {
            m_shown.insert(s.id, tools.first());
            updateButton(s.id);
        }
    }
    if (const Tool *t = m_tools->currentTool(); t && t->id() == QLatin1String("scrub")
        && m_doc->scene().kind != ProjectKind::Animation)
        m_tools->setCurrentTool(QStringLiteral("brush"));
}

QSize ToolStrip::sizeHint() const
{
    return QSize(kit::px(34) + 6, m_layout->sizeHint().height());
}

const ToolSlot *ToolStrip::slotOf(const QString &toolId) const
{
    for (const ToolSlot &s : m_slots)
        if (s.tools.contains(toolId))
            return &s;
    return nullptr;
}

void ToolStrip::rebuild()
{
    m_layout->addStretch(1);
    m_customiser = new BarCustomiser(QStringLiteral("strip"), this, m_layout, m_tools);
    QVector<std::pair<QString, kit::IconButton *>> made;
    for (const ToolSlot &s : std::as_const(m_slots)) {
        if (!m_tools->tool(m_shown.value(s.id)))
            continue;
        auto *b = new kit::IconButton(QString(), QString(), this);
        b->setShape(kit::IconButton::Shape::Round);
        b->setExtent(32);
        b->setCheckable(true);
        b->setHasMore(s.tools.size() > 1);
        b->setHoldable(true); // A long press with the pen opens its options
        m_buttons.insert(s.id, b);
        updateButton(s.id);
        const QString id = s.id;
        connect(b, &QToolButton::clicked, this, [this, id]() {
            const QString tool = m_shown.value(id);
            const Tool *current = m_tools->currentTool();
            if (current && current->id() == tool) {
                m_buttons.value(id)->setChecked(true);
                if (optionsOpen())
                    m_card->dismiss();
                else
                    openOptions(id);
            } else {
                m_tools->setCurrentTool(tool);
            }
        });
        connect(b, &kit::IconButton::held, this, [this, id]() {
            m_tools->setCurrentTool(m_shown.value(id));
            openOptions(id);
        });
        m_layout->addWidget(b, 0, Qt::AlignHCenter);
        made.append({ id, b });
    }
    m_layout->addSpacing(kit::px(6));
    m_chips = new ColourChips(m_doc, this);
    connect(m_chips, &ColourChips::clicked, this, [this]() { emit colourRequested(m_chips); });
    m_layout->addWidget(m_chips, 0, Qt::AlignHCenter);
    auto *swap = new kit::IconButton(QStringLiteral("actions/swap"),
        tr("Swap Colours"), this);
    swap->setExtent(28);
    connect(swap, &QToolButton::clicked, m_doc, &Document::swapColors);
    m_layout->addWidget(swap, 0, Qt::AlignHCenter);
    m_layout->addStretch(1);
    for (const auto &[id, button] : made)
        m_customiser->addItem(id, button);
    m_customiser->load();
}

void ToolStrip::updateButton(const QString &slotId)
{
    kit::IconButton *b = m_buttons.value(slotId);
    Tool *t = m_tools->tool(m_shown.value(slotId));
    if (!b || !t)
        return;
    b->setIcon(icon(t->iconName()));
    QString tip = t->name();
    if (QAction *a = m_tools->actionFor(t->id()); a && !a->shortcut().isEmpty())
        tip += QStringLiteral("  (%1)").arg(a->shortcut().toString(QKeySequence::NativeText));
    if (!t->description().isEmpty())
        tip += QLatin1Char('\n') + t->description();
    tip += QLatin1Char('\n') + tr("Click again for its options");
    b->setToolTip(tip);
    kit::setTipPicture(b, tipPicture(t->id()));
    b->setProperty("wpCommand", QStringLiteral("tool.") + t->id());
}

void ToolStrip::followTool(Tool *tool)
{
    const ToolSlot *s = tool ? slotOf(tool->id()) : nullptr;
    if (s) {
        m_shown.insert(s->id, tool->id());
        Preferences::instance()->setValue(QStringLiteral("interface/strip/") + s->id, tool->id());
        updateButton(s->id);
    }
    for (auto it = m_buttons.cbegin(); it != m_buttons.cend(); ++it)
        it.value()->setChecked(s && it.key() == s->id);
    if (optionsOpen()) {
        if (s && m_card->anchor() == m_buttons.value(s->id))
            m_view->setSiblings(offered(*s));
        else
            m_card->dismiss(); // The card belongs to the tool that was left
    }
}

bool ToolStrip::optionsOpen() const
{
    return m_card && m_card->isVisible();
}

void ToolStrip::openOptions(const QString &slotId)
{
    kit::IconButton *b = m_buttons.value(slotId);
    if (!b)
        return;
    if (!m_card) {
        m_card = new kit::Card(this);
        m_view = new ToolOptionsView(m_tools, m_card);
        m_card->setContent(m_view);
        connect(m_view, &ToolOptionsView::contentChanged, m_card, [this]() {
            if (m_card)
                m_card->adjust();
        });
    }
    for (const ToolSlot &s : std::as_const(m_slots))
        if (s.id == slotId)
            m_view->setSiblings(offered(s));
    m_view->setMaximumContentHeight(std::max(kit::px(200), window()->height() - kit::px(60)));
    m_card->openAt(b, Qt::RightEdge);
}

void ToolStrip::toggleOptions()
{
    if (optionsOpen()) {
        m_card->dismiss();
        return;
    }
    if (const Tool *t = m_tools->currentTool())
        if (const ToolSlot *s = slotOf(t->id()))
            openOptions(s->id);
}

void ToolStrip::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.fillRect(rect(), Theme::colors().window);
}

} // namespace wp
