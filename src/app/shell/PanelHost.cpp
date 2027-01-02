#include "app/shell/PanelHost.h"

#include "core/Document.h"

#include "app/Theme.h"
#include "widgets/kit/Kit.h"

#include <QAction>
#include <QApplication>
#include <QCloseEvent>
#include <QCoreApplication>
#include <QFile>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QScreen>
#include <QSplitter>
#include <QStackedWidget>
#include <QTimer>
#include <QToolTip>
#include <QVBoxLayout>

#include <algorithm>
#include <utility>

namespace wp {

namespace {

    constexpr const char *kAreaKeys[3] = { "left", "right", "bottom" };

    // A splitter with thin handles that light up under the pointer.
    class Splitter : public QSplitter {
    public:
        using QSplitter::QSplitter;

    protected:
        class Handle : public QSplitterHandle {
        public:
            using QSplitterHandle::QSplitterHandle;

        protected:
            void paintEvent(QPaintEvent *) override
            {
                QPainter p(this);
                const ThemeColors &c = Theme::colors();
                p.fillRect(rect(), c.window);
                if (underMouse())
                    p.fillRect(orientation() == Qt::Horizontal ? rect().adjusted(1, 0, -1, 0)
                                                               : rect().adjusted(0, 1, 0, -1),
                        c.accent);
            }
            bool event(QEvent *e) override
            {
                if (e->type() == QEvent::Enter || e->type() == QEvent::Leave)
                    update();
                return QSplitterHandle::event(e);
            }
        };
        QSplitterHandle *createHandle() override { return new Handle(orientation(), this); }
    };

    Splitter *makeSplitter(Qt::Orientation o, QWidget *parent)
    {
        auto *s = new Splitter(o, parent);
        s->setHandleWidth(4);
        s->setChildrenCollapsible(false);
        return s;
    }

    // Shows where a dragged panel will go.
    class DropMark : public QWidget {
    public:
        explicit DropMark(QWidget *parent)
            : QWidget(parent)
        {
            setAttribute(Qt::WA_TransparentForMouseEvents);
            hide();
        }

    protected:
        void paintEvent(QPaintEvent *) override
        {
            QPainter p(this);
            p.setRenderHint(QPainter::Antialiasing);
            QColor fill = Theme::colors().accent;
            fill.setAlpha(60);
            p.setBrush(fill);
            p.setPen(QPen(Theme::colors().accent, 2));
            p.drawRoundedRect(QRectF(rect()).adjusted(1, 1, -1, -1), 6, 6);
        }
    };

    // The window of a floating group. Closing it closes its panels.
    class FloatWindow : public QWidget {
    public:
        FloatWindow(PanelHost *host, PanelGroup *group)
            : QWidget(host->window(), Qt::Tool | Qt::WindowTitleHint | Qt::WindowCloseButtonHint)
            , m_host(host)
            , m_group(group)
        {
            auto *v = new QVBoxLayout(this);
            v->setContentsMargins(0, 0, 0, 0);
            v->addWidget(group);
        }

    protected:
        void closeEvent(QCloseEvent *e) override
        {
            e->accept();
            const QStringList ids = m_group ? m_group->ids() : QStringList();
            for (const QString &id : ids)
                m_host->close(id);
        }

    private:
        PanelHost *m_host;
        QPointer<PanelGroup> m_group;
    };

} // namespace

QString panelIconName(const QString &id)
{
    static const QHash<QString, QString> alias {
        { "onionskin", "onion" },
        { "layerproperties", "properties" },
        { "toolproperties", "tool" },
        { "timesheet", "timeline" },
        { "xsheet", "timeline" },
        { "functions", "effects" },
        { "substitutions", "library" },
        { "colourModel", "colourmodel" },
    };
    const QString name = QStringLiteral("cspui/panel-") + alias.value(id, id);
    return QFile::exists(QStringLiteral(":/icons/%1.svg").arg(name))
        ? name
        : QStringLiteral("cspui/panel-generic");
}

// ---- Tabs ------------------------------------------------------------------------

class PanelTabs : public QWidget {
    Q_OBJECT

public:
    explicit PanelTabs(PanelGroup *group)
        : QWidget(group)
        , m_group(group)
    {
        setMouseTracking(true);
        setFixedHeight(kit::px(28));
        connect(kit::KitNotifier::instance(), &kit::KitNotifier::metricsChanged, this,
            [this]() { setFixedHeight(kit::px(28)); });
    }

    QSize minimumSizeHint() const override { return QSize(kit::px(80), kit::px(28)); }

    QVector<QRect> tabs() const
    {
        // Names are shown while they fit; then only the current one keeps its name.
        const QFontMetrics fm(font());
        const int icon = kit::px(30);
        const int room = width() - 2 * kit::px(24);
        QVector<int> full;
        int total = 0;
        for (const QString &id : m_group->ids()) {
            full << icon + fm.horizontalAdvance(m_group->m_host->title(id)) + kit::px(8);
            total += full.last();
        }
        QVector<QRect> out;
        int x = 0;
        for (int i = 0; i < full.size(); ++i) {
            int w = full[i];
            if (total > room) {
                const int others = int(full.size() - 1) * icon;
                w = m_group->ids()[i] == m_group->current()
                    ? std::clamp(room - others, icon, full[i])
                    : icon;
            }
            out << QRect(x, 0, w, height());
            x += w;
        }
        return out;
    }

    int at(const QPoint &pos) const
    {
        const auto all = tabs();
        for (int i = 0; i < all.size(); ++i)
            if (all[i].contains(pos))
                return i;
        return -1;
    }

    QRect menuRect() const { return QRect(width() - kit::px(24), 0, kit::px(24), height()); }
    QRect foldRect() const { return menuRect().translated(-kit::px(22), 0); }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const ThemeColors &c = Theme::colors();
        p.fillRect(rect(), c.window);
        const auto all = tabs();
        for (int i = 0; i < all.size(); ++i) {
            const QString &id = m_group->ids()[i];
            const bool on = id == m_group->current() && !m_group->isFolded();
            const QRect &r = all[i];
            if (on) {
                p.setPen(Qt::NoPen);
                p.setBrush(kit::card());
                p.drawRoundedRect(QRectF(r).adjusted(0, 1, 0, kit::px(10)), kit::px(8), kit::px(8));
            } else if (m_hover == i) {
                p.setPen(Qt::NoPen);
                p.setBrush(kit::hover());
                p.drawRoundedRect(QRectF(r).adjusted(2, 3, -2, -3), kit::px(8), kit::px(8));
            }
            const int s = kit::iconSize();
            icon(panelIconName(id))
                .paint(&p, QRect(r.x() + kit::px(8), (height() - s) / 2, s, s), Qt::AlignCenter,
                    on || m_hover == i ? QIcon::Normal : QIcon::Disabled);
            const QRectF text(r.x() + kit::px(28), 0, r.width() - kit::px(30), height());
            if (text.width() > kit::px(14))
                kit::drawLabel(p, text, m_group->m_host->title(id), on ? c.text : c.textDim);
        }
        const int s = kit::px(14);
        auto mark = [&](const QRect &r, bool hovered, bool folded) {
            const QPointF m = QRectF(r).center();
            p.setPen(QPen(hovered ? c.text : c.textDim, 1.5, Qt::SolidLine, Qt::RoundCap,
                Qt::RoundJoin));
            p.setBrush(Qt::NoBrush);
            const double a = s * 0.27, b = s * 0.14;
            if (folded)
                p.drawPolyline(
                    QPolygonF { m + QPointF(-b, -a), m + QPointF(b, 0), m + QPointF(-b, a) });
            else
                p.drawPolyline(
                    QPolygonF { m + QPointF(-a, -b), m + QPointF(0, b), m + QPointF(a, -b) });
        };
        mark(foldRect(), m_hover == -2, m_group->isFolded());
        p.setPen(Qt::NoPen);
        p.setBrush(m_hover == -3 ? c.text : c.textDim);
        for (int i = -1; i <= 1; ++i)
            p.drawEllipse(QRectF(menuRect()).center() + QPointF(0, i * kit::px(4)), 1.3, 1.3);
    }

    void mousePressEvent(QMouseEvent *e) override
    {
        const QPoint pos = e->position().toPoint();
        m_press = -1;
        if (menuRect().contains(pos)) {
            m_group->showMenu(m_group->current(), e->globalPosition().toPoint());
            return;
        }
        if (e->button() == Qt::RightButton) {
            const int i = at(pos);
            m_group->showMenu(
                i >= 0 ? m_group->ids()[i] : m_group->current(), e->globalPosition().toPoint());
            return;
        }
        if (e->button() != Qt::LeftButton)
            return;
        if (foldRect().contains(pos)) {
            m_group->setFolded(!m_group->isFolded());
            return;
        }
        m_press = at(pos);
        m_pressPos = pos;
        m_dragging = false;
        if (m_press >= 0) {
            const QString id = m_group->ids()[m_press];
            m_group->setFolded(false);
            m_group->setCurrent(id);
        }
    }

    void mouseMoveEvent(QMouseEvent *e) override
    {
        const QPoint pos = e->position().toPoint();
        if (m_press >= 0 && (e->buttons() & Qt::LeftButton)) {
            if (!m_dragging && (pos - m_pressPos).manhattanLength() > 10) {
                m_dragging = true;
                m_dragId = m_group->ids().value(m_press);
                grabKeyboard();
            }
            if (m_dragging)
                m_group->m_host->dragMoved(m_dragId, e->globalPosition().toPoint());
            return;
        }
        const int h = menuRect().contains(pos) ? -3 : foldRect().contains(pos) ? -2 : at(pos);
        if (h != m_hover) {
            m_hover = h;
            update();
            const QStringList &ids = m_group->ids();
            QString tip;
            if (h == -2)
                tip = m_group->isFolded() ? tr("Unfold") : tr("Fold");
            else if (h == -3)
                tip = tr("Move, float or close");
            else if (h >= 0 && h < ids.size())
                tip = m_group->m_host->title(ids[h]);
            setToolTip(tip);
        }
    }

    void mouseReleaseEvent(QMouseEvent *e) override
    {
        if (m_dragging) {
            releaseKeyboard();
            m_dragging = false;
            m_press = -1;
            m_group->m_host->dragDropped(m_dragId, e->globalPosition().toPoint());
            return; // The group may be gone now
        }
        m_press = -1;
    }

    void mouseDoubleClickEvent(QMouseEvent *e) override
    {
        if (e->button() == Qt::LeftButton && !menuRect().contains(e->position().toPoint())
            && !foldRect().contains(e->position().toPoint()))
            m_group->setFolded(!m_group->isFolded());
    }

    void keyPressEvent(QKeyEvent *e) override
    {
        if (m_dragging && e->key() == Qt::Key_Escape) {
            releaseKeyboard();
            m_dragging = false;
            m_press = -1;
            m_group->m_host->dragCancelled();
            return;
        }
        QWidget::keyPressEvent(e);
    }

    void leaveEvent(QEvent *) override
    {
        m_hover = -1;
        update();
    }

private:
    PanelGroup *m_group;
    int m_hover = -1, m_press = -1;
    QPoint m_pressPos;
    QString m_dragId;
    bool m_dragging = false;
};

// ---- PanelGroup --------------------------------------------------------------------

namespace {

    // The card under the tabs.
    class GroupStack : public QStackedWidget {
    public:
        using QStackedWidget::QStackedWidget;
        // The current panel counts, not the widest one of the group.
        QSize minimumSizeHint() const override
        {
            return currentWidget() ? QSize(0, std::min(120, currentWidget()->minimumSizeHint().height()))
                                   : QSize();
        }
        QSize sizeHint() const override
        {
            return currentWidget() ? currentWidget()->sizeHint() : QSize();
        }

    protected:
        void paintEvent(QPaintEvent *) override
        {
            QPainter p(this);
            p.fillRect(rect(), kit::card());
        }
    };

} // namespace

PanelGroup::PanelGroup(PanelHost *host)
    : QWidget(host)
    , m_host(host)
    , m_header(new PanelTabs(this))
    , m_stack(new GroupStack(this))
{
    auto *v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);
    v->addWidget(m_header);
    v->addWidget(m_stack, 1);
}

QSize PanelGroup::minimumSizeHint() const
{
    if (m_folded)
        return QSize(0, m_header->isHidden() ? 0 : m_header->height());
    int need = kit::px(90);
    // A panel may say how low it can be; never more than a good part of the window.
    const QWidget *w = m_stack->currentWidget();
    if (const int own = w ? w->property("wpMinHeight").toInt() : 0)
        need = std::max(need,
            std::min(m_header->sizeHint().height() + kit::px(own), m_host->height() * 2 / 5));
    return QSize(0, need);
}

void PanelGroup::insert(const QString &id, int index)
{
    if (m_ids.contains(id))
        return;
    if (index < 0 || index > m_ids.size())
        index = int(m_ids.size());
    m_ids.insert(index, id);
    if (m_current.isEmpty())
        m_current = id;
    refresh();
}

void PanelGroup::remove(const QString &id)
{
    const int i = int(m_ids.indexOf(id));
    if (i < 0)
        return;
    m_ids.removeAt(i);
    if (m_host->isCreated(id)) {
        QWidget *w = m_host->panel(id);
        if (m_stack->indexOf(w) >= 0) {
            m_stack->removeWidget(w);
            w->hide();
            w->setParent(m_host);
        }
    }
    if (m_current == id)
        m_current = m_ids.value(std::min(i, int(m_ids.size()) - 1));
    refresh();
}

void PanelGroup::setCurrent(const QString &id)
{
    if (!m_ids.contains(id))
        return;
    m_current = id;
    refresh();
}

void PanelGroup::setFolded(bool folded)
{
    if (folded == m_folded)
        return;
    m_folded = folded;
    refresh();
}

void PanelGroup::setHeaderHidden(bool hidden)
{
    m_header->setVisible(!hidden);
}

void PanelGroup::refresh()
{
    m_stack->setVisible(!m_folded);
    // A folded or empty group does not make its panel: that waits until it is seen.
    if (!m_folded && !m_current.isEmpty()) {
        QWidget *w = m_host->panel(m_current);
        if (w && m_host->cardPanel() != m_current) {
            if (m_stack->indexOf(w) < 0)
                m_stack->addWidget(w);
            m_stack->setCurrentWidget(w);
        }
    }
    setSizePolicy(QSizePolicy::Preferred, m_folded ? QSizePolicy::Fixed : QSizePolicy::Expanding);
    setMaximumHeight(m_folded ? m_header->height() : QWIDGETSIZE_MAX);
    updateGeometry();
    m_header->update();
    emit changed();
}

int PanelGroup::tabIndexAt(const QPoint &global) const
{
    if (m_header->isHidden())
        return -1;
    const QPoint pos = m_header->mapFromGlobal(global);
    if (!m_header->rect().contains(pos))
        return -1;
    const auto all = static_cast<PanelTabs *>(m_header)->tabs();
    for (int i = 0; i < all.size(); ++i)
        if (pos.x() < all[i].center().x())
            return i;
    return int(all.size());
}

QRect PanelGroup::tabRect(int index) const
{
    const auto all = static_cast<PanelTabs *>(m_header)->tabs();
    const int x = index < all.size() ? all[index].left()
        : all.isEmpty()              ? 0
                                     : all.last().right();
    return QRect(m_header->mapTo(this, QPoint(x - 2, 2)), QSize(5, m_header->height() - 4));
}

void PanelGroup::showMenu(const QString &id, const QPoint &global)
{
    QMenu menu(this);
    using Area = PanelHost::Area;
    PanelHost *host = m_host;
    if (host->isFloating(id)) {
        menu.addAction(tr("Dock at the Right"), host, [=]() { host->moveTo(id, Area::Right); });
    } else {
        menu.addAction(tr("Float"), host, [=]() { host->floatPanel(id); });
        menu.addAction(tr("Move to the Left"), host, [=]() { host->moveTo(id, Area::Left, 0); });
        menu.addAction(tr("Move to the Right"), host, [=]() { host->moveTo(id, Area::Right); });
        menu.addAction(tr("Move to the Bottom"), host, [=]() { host->moveTo(id, Area::Bottom); });
    }
    menu.addAction(m_folded ? tr("Unfold") : tr("Fold"), this, [this]() { setFolded(!m_folded); });
    for (Area a : { Area::Left, Area::Right })
        if (host->splitter(a)->isAncestorOf(this))
            menu.addAction(tr("Shrink the Column to Icons"), host,
                [=]() { host->setColumnCollapsed(a, true); });
    menu.addSeparator();
    menu.addAction(tr("Close %1").arg(host->title(id)), host, [=]() { host->close(id); });
    QMenu *more = menu.addMenu(tr("Add a Panel Here"));
    QStringList ids = host->ids();
    std::sort(ids.begin(), ids.end(), [host](const QString &a, const QString &b) {
        return QString::localeAwareCompare(host->title(a), host->title(b)) < 0;
    });
    QPointer<PanelGroup> self(this);
    for (const QString &other : std::as_const(ids)) {
        if (m_ids.contains(other))
            continue;
        more->addAction(icon(panelIconName(other)), host->title(other), host, [=]() {
            if (self)
                host->moveToGroup(other, self);
        });
    }
    menu.exec(global);
}

// ---- PanelHost ---------------------------------------------------------------------

PanelHost::PanelHost(const AppContext &ctx, QWidget *centre, QWidget *parent)
    : QWidget(parent)
    , m_ctx(ctx)
    , m_outer(makeSplitter(Qt::Vertical, this))
    , m_middle(makeSplitter(Qt::Horizontal, m_outer))
{
    auto *h = new QHBoxLayout(this);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(0);
    for (int i = 0; i < 2; ++i) {
        m_strips[i] = new QWidget(this);
        m_strips[i]->setObjectName(i ? QStringLiteral("stripRight") : QStringLiteral("stripLeft"));
        auto *column = new QVBoxLayout(m_strips[i]);
        column->setContentsMargins(kit::px(3), kit::px(4), kit::px(3), kit::px(4));
        column->setSpacing(kit::px(2));
        m_strips[i]->hide();
    }
    h->addWidget(m_strips[0]);
    h->addWidget(m_outer, 1);
    h->addWidget(m_strips[1]);
    m_areas[int(Area::Left)] = makeSplitter(Qt::Vertical, m_middle);
    m_middle->addWidget(m_areas[int(Area::Left)]);
    m_middle->addWidget(centre);
    m_areas[int(Area::Right)] = makeSplitter(Qt::Vertical, m_middle);
    m_middle->addWidget(m_areas[int(Area::Right)]);
    m_outer->addWidget(m_middle);
    m_areas[int(Area::Bottom)] = makeSplitter(Qt::Horizontal, m_outer);
    m_outer->addWidget(m_areas[int(Area::Bottom)]);
    m_middle->setStretchFactor(1, 1);
    m_outer->setStretchFactor(0, 1);
    for (QSplitter *s : m_areas)
        s->hide();
    m_areas[int(Area::Left)]->setMinimumWidth(kit::px(180));
    m_areas[int(Area::Right)]->setMinimumWidth(kit::px(200));
    m_mark = new DropMark(this);
}

PanelHost::~PanelHost()
{
    // Panels may talk to the document while they go: nothing of ours listens any more.
    m_refreshPending = true;
    for (const QPointer<QWidget> &w : std::as_const(m_floating))
        delete w.data();
}

void PanelHost::add(const PanelInfo &info)
{
    if (!info.create || m_infos.contains(info.id))
        return;
    m_infos.insert(info.id, info);
    m_order << info.id;
    m_lastArea.insert(info.id,
        info.area == Qt::LeftDockWidgetArea         ? Area::Left
            : info.area == Qt::BottomDockWidgetArea ? Area::Bottom
                                                    : Area::Right);
    auto *a = new QAction(title(info.id), this);
    a->setObjectName(QStringLiteral("panel.") + info.id);
    a->setCheckable(true);
    a->setIcon(icon(panelIconName(info.id)));
    const QString id = info.id;
    connect(a, &QAction::triggered, this, [this, id]() { toggle(id); });
    connect(ThemeNotifier::instance(), &ThemeNotifier::themeChanged, a,
        [a, id]() { a->setIcon(icon(panelIconName(id))); });
    m_actions.insert(info.id, a);
    if (info.titleNow && m_ctx.doc) {
        const auto rename = [this, a, id]() {
            a->setText(title(id));
            const auto widgets = findChildren<QWidget *>();
            for (QWidget *w : widgets)
                w->update(); // Tabs paint the title as it is now
        };
        connect(m_ctx.doc, &Document::projectKindChanged, a, rename);
        connect(m_ctx.doc, &Document::projectReplaced, a, rename);
    }
}

QString PanelHost::title(const QString &id) const
{
    if (const auto it = m_infos.constFind(id); it != m_infos.cend() && it->titleNow)
        return it->titleNow(m_ctx);
    return QCoreApplication::translate("wp::Panels", m_infos.value(id).title);
}

QWidget *PanelHost::panel(const QString &id)
{
    if (QWidget *w = m_panels.value(id))
        return w;
    const auto it = m_infos.constFind(id);
    if (it == m_infos.cend())
        return nullptr;
    QWidget *w = it->create(m_ctx, this);
    if (w) {
        w->hide();
        m_panels.insert(id, w);
    }
    return w;
}

QVector<PanelGroup *> PanelHost::groups(Area area) const
{
    QVector<PanelGroup *> out;
    QSplitter *s = splitter(area);
    for (int i = 0; i < s->count(); ++i)
        if (auto *g = qobject_cast<PanelGroup *>(s->widget(i)))
            out << g;
    return out;
}

PanelGroup *PanelHost::groupOf(const QString &id) const
{
    for (Area a : { Area::Left, Area::Right, Area::Bottom })
        for (PanelGroup *g : groups(a))
            if (g->ids().contains(id))
                return g;
    for (const QPointer<QWidget> &w : m_floating)
        if (w)
            if (auto *g = w->findChild<PanelGroup *>(QString(), Qt::FindDirectChildrenOnly))
                if (g->ids().contains(id))
                    return g;
    return nullptr;
}

bool PanelHost::isOpen(const QString &id) const
{
    return groupOf(id) != nullptr;
}

bool PanelHost::isFloating(const QString &id) const
{
    PanelGroup *g = groupOf(id);
    return g && g->parentWidget() && g->parentWidget()->isWindow();
}

bool PanelHost::sideOf(const PanelGroup *group, Area *area) const
{
    for (Area a : { Area::Left, Area::Right, Area::Bottom })
        if (splitter(a)->isAncestorOf(group)) {
            *area = a;
            return true;
        }
    return false;
}

bool PanelHost::isShown(const QString &id) const
{
    if (!id.isEmpty() && id == m_cardId)
        return true;
    PanelGroup *g = groupOf(id);
    if (!g || g->isFolded() || g->current() != id || m_allHidden)
        return false;
    for (Area a : { Area::Left, Area::Right, Area::Bottom })
        if ((m_hidden[int(a)] || m_collapsed[int(a)]) && splitter(a)->isAncestorOf(g))
            return false;
    return true;
}

PanelGroup *PanelHost::newGroup(Area area, int index)
{
    auto *g = new PanelGroup(this);
    connect(g, &PanelGroup::changed, this, &PanelHost::scheduleRefresh);
    QSplitter *s = splitter(area);
    s->insertWidget(index < 0 || index > s->count() ? s->count() : index, g);
    s->setCollapsible(s->indexOf(g), false);
    return g;
}

PanelGroup *PanelHost::newFloatingGroup(const QRect &geometry)
{
    auto *g = new PanelGroup(this);
    connect(g, &PanelGroup::changed, this, &PanelHost::scheduleRefresh);
    auto *w = new FloatWindow(this, g);
    w->setGeometry(geometry);
    m_floating << w;
    return g;
}

void PanelHost::setBarred(const QStringList &ids)
{
    const QStringList before = std::exchange(m_barred, ids);
    for (const QString &id : before)
        if (QAction *a = m_actions.value(id); a && !ids.contains(id)) {
            a->setEnabled(true);
            a->setVisible(true);
        }
    for (const QString &id : ids) {
        if (isOpen(id))
            close(id);
        if (QAction *a = m_actions.value(id)) {
            a->setEnabled(false);
            a->setVisible(false); // Not a dead line in the Window menu
        }
    }
}

void PanelHost::open(const QString &id)
{
    if (!m_infos.contains(id) || m_barred.contains(id))
        return;
    PanelGroup *g = groupOf(id);
    if (!g && m_floatPlaces.contains(id)) {
        floatPanel(id, m_floatPlaces.take(id));
        return;
    }
    if (!g) {
        const Area area = m_lastArea.value(id, Area::Right);
        const auto all = groups(area);
        // Panels made for one place share it; others get the last group of
        // the column, so opening one does not squeeze all others.
        const QString kin = m_infos.value(id).tabGroup;
        for (PanelGroup *candidate : all)
            for (const QString &other : candidate->ids())
                if (!g && !kin.isEmpty() && m_infos.value(other).tabGroup == kin)
                    g = candidate;
        if (!g && all.size() >= 2)
            g = all.last();
        if (!g)
            g = newGroup(area);
        g->insert(id);
    }
    for (Area a : { Area::Left, Area::Right, Area::Bottom })
        if (splitter(a)->isAncestorOf(g))
            m_hidden[int(a)] = false;
    Area side;
    if (sideOf(g, &side) && m_collapsed[int(side)]) {
        g->setCurrent(id);
        refresh();
        openCard(id);
        return;
    }
    g->setFolded(false);
    g->setCurrent(id);
    if (isFloating(id))
        g->window()->raise();
    refresh();
    giveRoom(g);
}

// A panel just opened in a sliver of its column gets a usable height, taken
// from the largest of the others.
void PanelHost::giveRoom(PanelGroup *group)
{
    Area a;
    if (!sideOf(group, &a) || a == Area::Bottom || !splitter(a)->isVisible())
        return;
    QSplitter *s = splitter(a);
    s->refresh();
    QList<int> sizes = s->sizes();
    const int at = s->indexOf(group);
    int need = std::min(kit::px(300), s->height() * 2 / 3) - sizes.value(at);
    auto keep = [s](int i) {
        return std::max(kit::px(160), s->widget(i)->minimumSizeHint().height());
    };
    while (need > 0) {
        int from = -1;
        for (int i = 0; i < sizes.size(); ++i)
            if (i != at && sizes[i] > keep(i) && (from < 0 || sizes[i] - keep(i) > sizes[from] - keep(from)))
                from = i;
        if (from < 0)
            break;
        const int take = std::min(need, sizes[from] - keep(from));
        sizes[from] -= take;
        sizes[at] += take;
        need -= take;
    }
    s->setSizes(sizes);
}

void PanelHost::close(const QString &id)
{
    PanelGroup *g = groupOf(id);
    if (!g)
        return;
    if (m_cardId == id)
        closeCard();
    if (isFloating(id))
        m_floatPlaces.insert(id, g->window()->geometry());
    for (Area a : { Area::Left, Area::Right, Area::Bottom })
        if (splitter(a)->isAncestorOf(g))
            m_lastArea.insert(id, a);
    g->remove(id);
    removeEmpty();
    refresh();
}

void PanelHost::toggle(const QString &id)
{
    if (isShown(id))
        close(id);
    else
        open(id);
    if (QAction *a = m_actions.value(id))
        a->setChecked(isShown(id));
}

void PanelHost::moveTo(const QString &id, Area area, int groupIndex)
{
    closeCard();
    if (!m_infos.contains(id))
        return;
    if (PanelGroup *old = groupOf(id))
        old->remove(id);
    PanelGroup *g = newGroup(area, groupIndex);
    g->insert(id);
    m_lastArea.insert(id, area);
    m_hidden[int(area)] = false;
    removeEmpty();
    refresh();
}

void PanelHost::moveToGroup(const QString &id, PanelGroup *group, int tab)
{
    closeCard();
    if (!group || !m_infos.contains(id))
        return;
    PanelGroup *old = groupOf(id);
    if (old == group) {
        const int from = int(group->ids().indexOf(id));
        if (tab > from)
            --tab;
        if (tab == from)
            return;
    }
    if (old)
        old->remove(id);
    group->insert(id, tab);
    group->setFolded(false);
    group->setCurrent(id);
    removeEmpty();
    refresh();
}

void PanelHost::floatPanel(const QString &id, const QRect &geometry)
{
    closeCard();
    if (!m_infos.contains(id))
        return;
    QRect r = geometry;
    if (!r.isValid()) {
        PanelGroup *old = groupOf(id);
        const QSize size = old && !old->isFolded() ? old->size() : QSize(kit::px(280), kit::px(420));
        const QPoint middle = mapToGlobal(rect().center());
        r = QRect(middle - QPoint(size.width() / 2, size.height() / 2), size);
    }
    if (PanelGroup *old = groupOf(id))
        old->remove(id);
    PanelGroup *g = newFloatingGroup(r);
    g->insert(id);
    removeEmpty();
    refresh();
}

void PanelHost::removeEmpty()
{
    for (Area a : { Area::Left, Area::Right, Area::Bottom })
        for (PanelGroup *g : groups(a))
            if (g->ids().isEmpty()) {
                g->hide();
                g->setParent(nullptr);
                g->deleteLater(); // A click in its tabs may be running
            }
    for (int i = int(m_floating.size()) - 1; i >= 0; --i) {
        QWidget *w = m_floating[i];
        auto *g = w ? w->findChild<PanelGroup *>(QString(), Qt::FindDirectChildrenOnly) : nullptr;
        if (g && !g->ids().isEmpty())
            continue;
        if (w) {
            w->hide();
            w->deleteLater();
        }
        m_floating.removeAt(i);
    }
}

void PanelHost::setAreaHidden(Area area, bool hidden)
{
    if (m_hidden[int(area)] == hidden)
        return;
    closeCard();
    m_hidden[int(area)] = hidden;
    refresh();
}

void PanelHost::setPanelsHidden(bool hidden)
{
    if (m_allHidden == hidden)
        return;
    closeCard();
    m_allHidden = hidden;
    refresh();
}

void PanelHost::scheduleRefresh()
{
    if (m_refreshPending)
        return;
    m_refreshPending = true;
    QTimer::singleShot(0, this, [this]() {
        m_refreshPending = false;
        refresh();
    });
}

void PanelHost::refresh()
{
    for (Area a : { Area::Left, Area::Right, Area::Bottom }) {
        const auto all = groups(a);
        splitter(a)->setVisible(
            !all.isEmpty() && !m_hidden[int(a)] && !m_collapsed[int(a)] && !m_allHidden);
        for (PanelGroup *g : all)
            g->setHeaderHidden(a == Area::Bottom && all.size() == 1 && g->ids().size() == 1
                && !g->isFolded());
    }
    for (const QPointer<QWidget> &w : std::as_const(m_floating)) {
        if (!w)
            continue;
        if (auto *g = w->findChild<PanelGroup *>(QString(), Qt::FindDirectChildrenOnly)) {
            w->setWindowTitle(title(g->current()));
            g->setHeaderHidden(g->ids().size() == 1);
        }
        w->setVisible(!m_allHidden && window()->isVisible());
    }
    refreshStrips();
    for (auto it = m_actions.cbegin(); it != m_actions.cend(); ++it)
        it.value()->setChecked(isShown(it.key()));
    emit changed();
}

// ---- Icon strips ---------------------------------------------------------------------

void PanelHost::refreshStrips()
{
    for (int i = 0; i < 2; ++i) {
        const Area a = i ? Area::Right : Area::Left;
        QStringList ids;
        for (PanelGroup *g : groups(a))
            ids << g->ids();
        if (ids.isEmpty())
            m_collapsed[int(a)] = false;
        const bool shown = m_collapsed[int(a)] && !m_hidden[int(a)] && !m_allHidden;
        m_strips[i]->setVisible(shown);
        if (!shown || ids == m_stripIds[i])
            continue;
        m_stripIds[i] = ids;
        qDeleteAll(m_strips[i]->findChildren<QWidget *>(QString(), Qt::FindDirectChildrenOnly));
        auto *column = static_cast<QVBoxLayout *>(m_strips[i]->layout());
        while (QLayoutItem *item = column->takeAt(0))
            delete item;
        auto *back = new kit::IconButton(
            i ? QStringLiteral("cspui/chevron-left") : QStringLiteral("cspui/chevron-right"),
            tr("Show the panels again"), m_strips[i]);
        back->setObjectName(QStringLiteral("stripExpand"));
        connect(back, &QAbstractButton::clicked, this, [this, a]() { setColumnCollapsed(a, false); },
            Qt::QueuedConnection);
        column->addWidget(back);
        column->addSpacing(kit::px(6));
        for (const QString &id : std::as_const(ids)) {
            auto *b = new kit::IconButton(panelIconName(id), title(id), m_strips[i]);
            b->setObjectName(QStringLiteral("strip.") + id);
            connect(b, &QAbstractButton::clicked, this,
                [this, id]() { m_cardId == id ? closeCard() : openCard(id); });
            column->addWidget(b);
            b->show();
        }
        back->show();
        column->addStretch();
    }
}

void PanelHost::setColumnCollapsed(Area area, bool collapsed)
{
    if (area == Area::Bottom || m_collapsed[int(area)] == collapsed)
        return;
    closeCard();
    if (collapsed)
        m_columnWidth[int(area)] = splitter(area)->width();
    m_collapsed[int(area)] = collapsed;
    refresh();
    if (!collapsed) {
        QList<int> sizes = m_middle->sizes();
        const int at = area == Area::Left ? 0 : 2;
        const int want = std::max(m_columnWidth[int(area)], splitter(area)->minimumWidth());
        sizes[1] -= want - sizes[at];
        sizes[at] = want;
        m_middle->setSizes(sizes);
    }
}

void PanelHost::openCard(const QString &id)
{
    closeCard();
    PanelGroup *g = groupOf(id);
    Area a;
    if (!g || !sideOf(g, &a) || !m_collapsed[int(a)])
        return;
    const int i = a == Area::Right ? 1 : 0;
    auto *anchor = m_strips[i]->findChild<QWidget *>(QStringLiteral("strip.") + id);
    QWidget *w = panel(id);
    if (!anchor || !w)
        return;
    if (!m_card) {
        m_card = new kit::Card(this);
        connect(m_card, &kit::Card::closed, this, [this]() {
            const QString was = std::exchange(m_cardId, QString());
            QWidget *borrowed = m_panels.value(was);
            if (!borrowed)
                return;
            borrowed->hide();
            borrowed->setParent(this);
            if (PanelGroup *home = groupOf(was))
                home->setCurrent(home->current()); // Takes it back
            scheduleRefresh();
        });
    }
    m_cardId = id;
    auto *holder = new QWidget;
    auto *v = new QVBoxLayout(holder);
    v->setContentsMargins(0, 0, 0, 0);
    v->addWidget(w);
    holder->setFixedSize(std::max(m_columnWidth[int(a)], kit::px(260)),
        std::clamp(w->sizeHint().height(), kit::px(560), std::max(kit::px(560), height() - kit::px(40))));
    w->show();
    m_card->setContent(holder);
    m_card->openAt(anchor, i ? Qt::LeftEdge : Qt::RightEdge);
    refresh();
}

void PanelHost::closeCard()
{
    if (m_card && !m_cardId.isEmpty())
        m_card->dismiss();
}

// ---- Dragging ------------------------------------------------------------------------

PanelHost::Drop PanelHost::dropAt(const QString &id, const QPoint &global) const
{
    Drop d;
    const QPoint pos = mapFromGlobal(global);
    for (Area a : { Area::Left, Area::Right, Area::Bottom }) {
        QSplitter *s = splitter(a);
        if (s->isHidden())
            continue;
        const auto all = groups(a);
        for (int i = 0; i < all.size(); ++i) {
            PanelGroup *g = all[i];
            const int tab = g->tabIndexAt(global);
            if (tab >= 0) {
                d.kind = Drop::Kind::Tab;
                d.group = g;
                d.index = tab;
                d.mark = QRect(g->mapTo(this, g->tabRect(tab).topLeft()), g->tabRect(tab).size());
                return d;
            }
            const QRect r(g->mapTo(this, QPoint(0, 0)), g->size());
            if (!r.contains(pos))
                continue;
            // The near half of a group: a new group before or after it.
            const bool row = a == Area::Bottom;
            const bool before
                = row ? pos.x() < r.center().x() : pos.y() < r.center().y();
            if (g->ids() == QStringList { id })
                return d; // Next to itself: nothing would change
            d.kind = Drop::Kind::Between;
            d.area = a;
            d.index = s->indexOf(g) + (before ? 0 : 1);
            d.mark = r;
            if (row)
                before ? d.mark.setRight(r.center().x()) : d.mark.setLeft(r.center().x());
            else
                before ? d.mark.setBottom(r.center().y()) : d.mark.setTop(r.center().y());
            return d;
        }
    }
    if (rect().contains(pos)) {
        const int edge = kit::px(60);
        auto side = [&](Area a, const QRect &mark) {
            d.kind = Drop::Kind::Side;
            d.area = a;
            d.mark = mark;
            return d;
        };
        if (pos.x() > width() - edge && splitter(Area::Right)->isHidden())
            return side(Area::Right, rect().adjusted(width() - kit::px(280), 0, 0, 0));
        if (pos.x() < edge && splitter(Area::Left)->isHidden())
            return side(Area::Left, rect().adjusted(0, 0, kit::px(280) - width(), 0));
        if (pos.y() > height() - edge && splitter(Area::Bottom)->isHidden())
            return side(Area::Bottom, rect().adjusted(0, height() - kit::px(200), 0, 0));
    }
    d.kind = Drop::Kind::Float;
    d.mark = QRect(pos - QPoint(kit::px(60), kit::px(12)), QSize(kit::px(260), kit::px(320)));
    return d;
}

void PanelHost::dragMoved(const QString &id, const QPoint &global)
{
    const Drop d = dropAt(id, global);
    m_mark->setVisible(d.kind != Drop::Kind::None);
    if (d.kind == Drop::Kind::None)
        return;
    m_mark->setGeometry(d.mark);
    m_mark->raise();
}

void PanelHost::dragDropped(const QString &id, const QPoint &global)
{
    m_mark->hide();
    const Drop d = dropAt(id, global);
    switch (d.kind) {
    case Drop::Kind::Tab:
        moveToGroup(id, d.group, d.index);
        break;
    case Drop::Kind::Between:
    case Drop::Kind::Side:
        moveTo(id, d.area, d.kind == Drop::Kind::Side ? -1 : d.index);
        break;
    case Drop::Kind::Float:
        floatPanel(id, QRect(global - QPoint(kit::px(60), kit::px(12)),
                           QSize(kit::px(280), kit::px(420))));
        break;
    case Drop::Kind::None:
        break;
    }
}

void PanelHost::dragCancelled()
{
    m_mark->hide();
}

// ---- Layout --------------------------------------------------------------------------

QJsonObject PanelHost::layout() const
{
    auto groupJson = [](const PanelGroup *g) {
        QJsonObject o { { "ids", QJsonArray::fromStringList(g->ids()) }, { "current", g->current() } };
        if (g->isFolded())
            o["folded"] = true;
        return o;
    };
    QJsonObject out;
    for (Area a : { Area::Left, Area::Right, Area::Bottom }) {
        const auto all = groups(a);
        if (all.isEmpty())
            continue;
        QJsonArray list;
        const QList<int> sizes = splitter(a)->sizes();
        for (int i = 0; i < all.size(); ++i) {
            QJsonObject o = groupJson(all[i]);
            if (!all[i]->isFolded() && sizes.value(i) > 0)
                o["size"] = sizes.value(i);
            list << o;
        }
        QJsonObject area { { "groups", list } };
        const int size = a == Area::Bottom ? splitter(a)->height() : splitter(a)->width();
        if (splitter(a)->isVisible())
            area["size"] = size;
        if (m_hidden[int(a)])
            area["hidden"] = true;
        if (m_collapsed[int(a)]) {
            area["strip"] = true;
            area["size"] = m_columnWidth[int(a)];
        }
        out[QLatin1String(kAreaKeys[int(a)])] = area;
    }
    QJsonArray floats;
    for (const QPointer<QWidget> &w : m_floating)
        if (w)
            if (auto *g = w->findChild<PanelGroup *>(QString(), Qt::FindDirectChildrenOnly)) {
                QJsonObject o = groupJson(g);
                const QRect r = w->geometry();
                o["rect"] = QJsonArray { r.x(), r.y(), r.width(), r.height() };
                floats << o;
            }
    if (!floats.isEmpty())
        out["floating"] = floats;
    QJsonObject places;
    for (auto it = m_floatPlaces.cbegin(); it != m_floatPlaces.cend(); ++it)
        places[it.key()]
            = QJsonArray { it->x(), it->y(), it->width(), it->height() };
    if (!places.isEmpty())
        out["floatPlaces"] = places;
    return out;
}

void PanelHost::applyLayout(const QJsonObject &layout)
{
    closeCard();
    for (const QString &id : std::as_const(m_order))
        if (PanelGroup *g = groupOf(id))
            g->remove(id);
    removeEmpty();

    auto fill = [this](PanelGroup *g, const QJsonObject &o) {
        for (const QJsonValue &v : o.value("ids").toArray())
            if (m_infos.contains(v.toString()) && !m_barred.contains(v.toString()) && !isOpen(v.toString()))
                g->insert(v.toString());
        g->setCurrent(o.value("current").toString());
        g->setFolded(o.value("folded").toBool());
    };
    QList<int> middle { kit::px(250), 100000, kit::px(262) };
    int bottom = kit::px(180);
    for (Area a : { Area::Left, Area::Right, Area::Bottom }) {
        const QJsonObject area = layout.value(QLatin1String(kAreaKeys[int(a)])).toObject();
        m_hidden[int(a)] = area.value("hidden").toBool();
        m_collapsed[int(a)] = a != Area::Bottom && area.value("strip").toBool();
        if (m_collapsed[int(a)])
            m_columnWidth[int(a)] = area.value("size").toInt();
        QList<int> sizes;
        for (const QJsonValue &v : area.value("groups").toArray()) {
            // Fold first: a folded group must not create its panel.
            const QJsonObject o = v.toObject();
            auto *g = newGroup(a);
            g->setFolded(o.value("folded").toBool());
            fill(g, o);
            if (g->ids().isEmpty())
                continue;
            sizes << (g->isFolded() ? kit::px(28) : o.value("size").toInt(400));
        }
        removeEmpty();
        if (!sizes.isEmpty())
            splitter(a)->setSizes(sizes);
        const int size = area.value("size").toInt();
        if (size > 0 && a == Area::Bottom)
            bottom = size;
        else if (size > 0)
            middle[a == Area::Left ? 0 : 2] = size;
    }
    const QJsonObject places = layout.value("floatPlaces").toObject();
    for (auto it = places.begin(); it != places.end(); ++it) {
        const QJsonArray r = it.value().toArray();
        m_floatPlaces.insert(it.key(),
            QRect(r.at(0).toInt(), r.at(1).toInt(), r.at(2).toInt(), r.at(3).toInt()));
    }
    for (const QJsonValue &v : layout.value("floating").toArray()) {
        const QJsonArray r = v.toObject().value("rect").toArray();
        QRect rect(r.at(0).toInt(), r.at(1).toInt(), std::max(120, r.at(2).toInt()),
            std::max(80, r.at(3).toInt()));
        // A screen may have gone since.
        const auto screens = QGuiApplication::screens();
        if (std::none_of(screens.begin(), screens.end(),
                [&](QScreen *s) { return s->availableGeometry().intersects(rect); }))
            rect.moveCenter(mapToGlobal(this->rect().center()));
        fill(newFloatingGroup(rect), v.toObject());
    }
    removeEmpty();
    refresh();
    const int width = std::max(this->width(), 600), height = std::max(this->height(), 400);
    if (splitter(Area::Left)->isHidden())
        middle[0] = 0;
    if (splitter(Area::Right)->isHidden())
        middle[2] = 0;
    middle[1] = std::max(200, width - middle[0] - middle[2]);
    m_middle->setSizes(middle);
    m_outer->setSizes({ std::max(150, height - bottom), bottom });
}

} // namespace wp

#include "PanelHost.moc"
