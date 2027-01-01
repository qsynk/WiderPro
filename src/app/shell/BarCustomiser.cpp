#include "app/shell/BarCustomiser.h"

#include "app/ActionManager.h"
#include "app/Preferences.h"
#include "app/Theme.h"
#include "app/prefs/PreferencesDialog.h"
#include "core/BrushLibrary.h"
#include "panels/brushes/BrushListModel.h"
#include "tools/ToolManager.h"
#include "widgets/kit/Kit.h"

#include <QAction>
#include <QBoxLayout>
#include <QContextMenuEvent>
#include <QGraphicsOpacityEffect>
#include <QMap>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QToolButton>

#include <algorithm>

namespace wp {

namespace {

    QString plain(QString s)
    {
        s.remove(QLatin1Char('&'));
        if (s.endsWith(QStringLiteral("...")))
            s.chop(3);
        return s.trimmed();
    }

    // For things without a picture of their own: the first letters.
    QIcon letterIcon(const QString &name, const QString &under)
    {
        QString letters;
        for (const QString &word : name.split(QLatin1Char(' '), Qt::SkipEmptyParts))
            if (word.at(0).isLetterOrNumber() && letters.size() < 2)
                letters += word.at(0).toUpper();
        QPixmap pm(48, 48);
        pm.fill(Qt::transparent);
        QPainter p(&pm);
        p.setRenderHint(QPainter::Antialiasing);
        QFont f = p.font();
        f.setBold(true);
        f.setPixelSize(under.isEmpty() ? 28 : 22);
        p.setFont(f);
        p.setPen(Theme::colors().text);
        p.drawText(QRect(0, 0, 48, under.isEmpty() ? 48 : 32), Qt::AlignCenter, letters);
        if (!under.isEmpty())
            icon(under).paint(&p, QRect(14, 28, 20, 20));
        return QIcon(pm);
    }

    void chooseBrush(ToolManager *tools, const QString &presetId)
    {
        const BrushPreset *preset = BrushLibrary::instance()->preset(presetId);
        if (!preset || !tools)
            return;
        const QString tool = BrushListModel::toolIdForGroup(preset->group);
        BrushListModel::rememberUse(presetId);
        BrushLibrary::instance()->setCurrentPresetId(tool, presetId);
        tools->setCurrentTool(tool);
    }

} // namespace

BarCustomiser::BarCustomiser(const QString &name, QWidget *bar, QBoxLayout *layout, ToolManager *tools)
    : QObject(bar)
    , m_name(name)
    , m_bar(bar)
    , m_layout(layout)
    , m_tools(tools)
{
    bar->installEventFilter(this);
}

QString BarCustomiser::key(const char *what) const
{
    const QString bar = m_profile.isEmpty() ? m_name : m_name + QLatin1Char('/') + m_profile;
    return QStringLiteral("interface/%1/%2").arg(bar, QString::fromLatin1(what));
}

void BarCustomiser::addItem(const QString &id, QWidget *widget)
{
    if (m_start < 0)
        m_start = m_layout->indexOf(widget);
    m_items.append({ id, widget, false, false });
    m_usual << id;
    watch(widget);
}

void BarCustomiser::watch(QWidget *widget)
{
    widget->installEventFilter(this);
}

int BarCustomiser::indexOf(const QString &id) const
{
    for (int i = 0; i < m_items.size(); ++i)
        if (m_items[i].id == id)
            return i;
    return -1;
}

int BarCustomiser::indexOf(const QObject *widget) const
{
    for (int i = 0; i < m_items.size(); ++i)
        if (m_items[i].widget == widget)
            return i;
    return -1;
}

void BarCustomiser::setProfile(const QString &profile, const QStringList &unfit)
{
    if (profile == m_profile)
        return;
    setEditing(false);
    m_profile = profile;
    m_unfit = unfit;
    // Back to the built-in items in their usual order, then what was saved.
    for (int i = int(m_items.size()) - 1; i >= 0; --i)
        if (m_items[i].added) {
            if (QWidget *w = m_items[i].widget) {
                m_layout->removeWidget(w);
                w->hide();
                w->deleteLater();
            }
            m_items.removeAt(i);
        }
    std::stable_sort(m_items.begin(), m_items.end(),
        [this](const Item &a, const Item &b) { return m_usual.indexOf(a.id) < m_usual.indexOf(b.id); });
    load();
    emit changed();
}

void BarCustomiser::load()
{
    Preferences *prefs = Preferences::instance();
    for (const QString &id : prefs->value(key("added")).toStringList())
        if (indexOf(id) < 0)
            if (QWidget *w = makeButton(id))
                m_items.append({ id, w, true, false });
    const QStringList hidden = prefs->settings().contains(key("hidden"))
        ? prefs->value(key("hidden")).toStringList()
        : m_unfit;
    for (Item &item : m_items)
        item.hidden = hidden.contains(item.id);
    const QStringList order = prefs->value(key("order")).toStringList();
    if (!order.isEmpty()) {
        // Items the saved order does not know stay where they were.
        QVector<Item> sorted;
        for (const QString &id : order)
            if (const int i = indexOf(id); i >= 0)
                sorted.append(m_items.takeAt(i));
        for (int i = 0; i < m_items.size(); ++i) {
            const int usual = int(m_usual.indexOf(m_items[i].id));
            sorted.insert(usual < 0 ? sorted.size() : std::min<qsizetype>(usual, sorted.size()), m_items[i]);
        }
        m_items = sorted;
    }
    apply();
}

void BarCustomiser::save()
{
    QStringList order, hidden, added;
    for (const Item &item : std::as_const(m_items)) {
        order << item.id;
        if (item.hidden)
            hidden << item.id;
        if (item.added)
            added << item.id;
    }
    Preferences *prefs = Preferences::instance();
    prefs->setValue(key("order"), order);
    prefs->setValue(key("hidden"), hidden);
    prefs->setValue(key("added"), added);
    emit changed();
}

void BarCustomiser::apply()
{
    if (m_start < 0)
        return;
    for (const Item &item : std::as_const(m_items))
        if (item.widget)
            m_layout->removeWidget(item.widget);
    int at = m_start;
    const Qt::Alignment align = m_layout->direction() == QBoxLayout::TopToBottom ? Qt::AlignHCenter : Qt::Alignment();
    for (const Item &item : std::as_const(m_items)) {
        if (!item.widget)
            continue;
        m_layout->insertWidget(at++, item.widget, 0, align);
        item.widget->setVisible(m_editing || !item.hidden);
        if (m_editing && item.hidden) {
            auto *faded = new QGraphicsOpacityEffect(item.widget);
            faded->setOpacity(0.3);
            item.widget->setGraphicsEffect(faded);
        } else {
            item.widget->setGraphicsEffect(nullptr);
        }
    }
    if (m_addButton) {
        m_layout->removeWidget(m_addButton);
        m_layout->removeWidget(m_doneButton);
        m_layout->insertWidget(at++, m_addButton, 0, align);
        m_layout->insertWidget(at, m_doneButton, 0, align);
    }
    m_bar->updateGeometry();
}

void BarCustomiser::setEditing(bool on)
{
    if (on == m_editing)
        return;
    m_editing = on;
    if (on) {
        auto *add = new kit::IconButton(QStringLiteral("actions/add"), tr("Add a button"), m_bar);
        add->setObjectName(QStringLiteral("customiseAdd"));
        connect(add, &QToolButton::clicked, this, [this, add]() {
            QMenu menu(add);
            fillAddMenu(&menu);
            menu.exec(add->mapToGlobal(add->rect().topRight()));
        });
        auto *done = new kit::IconButton(QStringLiteral("actions/check"),
            tr("Done customising\nClick a button to hide or show it, drag to move it."), m_bar);
        done->setObjectName(QStringLiteral("customiseDone"));
        done->setCheckable(true);
        done->setChecked(true);
        connect(done, &QToolButton::clicked, this, [this]() { setEditing(false); });
        m_addButton = add;
        m_doneButton = done;
    } else {
        for (QWidget *w : { m_addButton, m_doneButton }) {
            m_layout->removeWidget(w);
            w->hide();
            w->deleteLater();
        }
        m_addButton = m_doneButton = nullptr;
    }
    apply();
}

QStringList BarCustomiser::shownIds() const
{
    QStringList out;
    for (const Item &item : m_items)
        if (!item.hidden)
            out << item.id;
    return out;
}

void BarCustomiser::setHidden(const QString &id, bool hidden)
{
    const int i = indexOf(id);
    if (i < 0 || m_items[i].hidden == hidden)
        return;
    m_items[i].hidden = hidden;
    apply();
    save();
}

void BarCustomiser::move(const QString &id, int to)
{
    const int from = indexOf(id);
    to = std::clamp(to, 0, int(m_items.size()) - 1);
    if (from < 0 || from == to)
        return;
    m_items.move(from, to);
    apply();
    save();
}

QWidget *BarCustomiser::makeButton(const QString &id)
{
    const QString kind = id.section(QLatin1Char(':'), 0, 0), what = id.section(QLatin1Char(':'), 1);
    QString name;
    QIcon picture;
    auto *b = new kit::IconButton(QString(), QString(), m_bar);
    b->setExtent(m_layout->direction() == QBoxLayout::TopToBottom ? 32 : 30);
    if (kind == QLatin1String("cmd")) {
        QAction *a = ActionManager::instance()->action(what);
        if (a) {
            name = plain(a->text());
            picture = a->icon().isNull() ? letterIcon(name, {}) : a->icon();
            connect(b, &QToolButton::clicked, a, [a, b]() {
                b->setChecked(false);
                if (a->isEnabled())
                    a->trigger();
            });
        }
    } else if (kind == QLatin1String("brush")) {
        if (const BrushPreset *p = BrushLibrary::instance()->preset(what)) {
            name = p->name;
            picture = letterIcon(name, QStringLiteral("tools/brush"));
            connect(b, &QToolButton::clicked, this, [this, what]() { chooseBrush(m_tools, what); });
        }
    } else if (kind == QLatin1String("group")) {
        for (const BrushGroup &group : BrushLibrary::instance()->groups()) {
            if (group.id != what)
                continue;
            name = group.name;
            picture = group.icon.isEmpty() ? letterIcon(name, {}) : icon(group.icon);
            connect(b, &QToolButton::clicked, this, [this, b, what]() {
                QMenu menu(b);
                for (const BrushPreset *p : BrushLibrary::instance()->presets(what))
                    menu.addAction(p->name, this, [this, id = p->id]() { chooseBrush(m_tools, id); });
                menu.exec(b->mapToGlobal(b->rect().topRight()));
            });
        }
    }
    if (name.isEmpty()) { // Gone: a removed brush or a command of another build
        delete b;
        return nullptr;
    }
    b->setObjectName(id);
    b->setIcon(picture);
    b->setToolTip(name);
    watch(b);
    return b;
}

bool BarCustomiser::add(const QString &id)
{
    if (const int i = indexOf(id); i >= 0) {
        setHidden(id, false);
        return true;
    }
    QWidget *w = makeButton(id);
    if (!w)
        return false;
    m_items.append({ id, w, true, false });
    apply();
    save();
    return true;
}

void BarCustomiser::remove(const QString &id)
{
    const int i = indexOf(id);
    if (i < 0 || !m_items[i].added)
        return;
    if (QWidget *w = m_items[i].widget) {
        m_layout->removeWidget(w);
        w->hide();
        w->deleteLater();
    }
    m_items.removeAt(i);
    apply();
    save();
}

void BarCustomiser::reset()
{
    for (const Item &item : QVector<Item>(m_items))
        if (item.added)
            remove(item.id);
    for (Item &item : m_items)
        item.hidden = m_unfit.contains(item.id);
    std::stable_sort(m_items.begin(), m_items.end(),
        [this](const Item &a, const Item &b) { return m_usual.indexOf(a.id) < m_usual.indexOf(b.id); });
    apply();
    save();
}

void BarCustomiser::fillAddMenu(QMenu *menu)
{
    QMenu *commands = menu->addMenu(tr("Command"));
    QMap<QString, QMenu *> groups;
    for (const ActionManager::Info &info : ActionManager::instance()->all()) {
        if (!info.action || plain(info.action->text()).isEmpty())
            continue;
        QMenu *&sub = groups[info.category];
        if (!sub)
            sub = commands->addMenu(info.category);
        sub->addAction(info.action->icon(), plain(info.action->text()), this,
            [this, id = info.id]() { add(QStringLiteral("cmd:") + id); });
    }
    BrushLibrary *lib = BrushLibrary::instance();
    QMenu *brushes = menu->addMenu(tr("Brush"));
    QMenu *sets = menu->addMenu(tr("Brush group"));
    for (const BrushGroup &group : lib->groups()) {
        sets->addAction(group.name, this, [this, id = group.id]() { add(QStringLiteral("group:") + id); });
        QMenu *sub = brushes->addMenu(group.name);
        for (const BrushPreset *p : lib->presets(group.id))
            sub->addAction(p->name, this, [this, id = p->id]() { add(QStringLiteral("brush:") + id); });
    }
}

QString BarCustomiser::nameOf(const Item &item) const
{
    if (!item.widget)
        return {};
    QString name = item.widget->toolTip().section(QLatin1Char('\n'), 0, 0).section(QStringLiteral("  ("), 0, 0);
    return name.isEmpty() ? item.widget->accessibleName() : name;
}

QString BarCustomiser::commandOf(const Item &item) const
{
    if (item.id.startsWith(QLatin1String("cmd:")))
        return item.id.mid(4);
    return item.widget ? item.widget->property("wpCommand").toString() : QString();
}

QMenu *BarCustomiser::buttonMenu(const QString &id)
{
    auto *menu = new QMenu(m_bar);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    const int i = indexOf(id);
    if (i >= 0) {
        const Item item = m_items[i];
        QAction *title = menu->addAction(nameOf(item));
        title->setEnabled(false);
        const QString command = commandOf(item);
        if (!command.isEmpty())
            menu->addAction(tr("Set shortcut..."), this, [this, command]() {
                PreferencesDialog dlg(m_bar->window());
                dlg.recordShortcut(command);
                dlg.exec();
            });
        // A click opens the options of the tool; here too, for those who look.
        if (auto *button = qobject_cast<kit::IconButton *>(item.widget.data()); button && m_name == QLatin1String("strip") && !item.added)
            menu->addAction(tr("Options"), button, [button]() { emit button->held(); });
        if (item.added)
            menu->addAction(tr("Remove button"), this, [this, id]() { remove(id); });
        else
            menu->addAction(item.hidden ? tr("Show button") : tr("Hide button"), this,
                [this, id, hidden = item.hidden]() { setHidden(id, !hidden); });
        menu->addSeparator();
    }
    menu->addAction(m_editing ? tr("Done customising") : tr("Customise..."), this,
        [this]() { setEditing(!m_editing); });
    fillAddMenu(menu->addMenu(tr("Add")));
    menu->addAction(tr("Reset to the usual buttons"), this, &BarCustomiser::reset);
    return menu;
}

bool BarCustomiser::eventFilter(QObject *watched, QEvent *event)
{
    const int i = indexOf(watched);
    if (event->type() == QEvent::ContextMenu && (i >= 0 || watched == m_bar)) {
        auto *context = static_cast<QContextMenuEvent *>(event);
        buttonMenu(i >= 0 ? m_items[i].id : QString())->popup(context->globalPos());
        return true;
    }
    if (!m_editing || i < 0)
        return false;
    switch (event->type()) {
    case QEvent::MouseButtonPress:
    case QEvent::MouseButtonDblClick: {
        auto *mouse = static_cast<QMouseEvent *>(event);
        if (mouse->button() == Qt::LeftButton) {
            m_pressed = m_items[i].id;
            m_pressPos = mouse->globalPosition().toPoint();
            m_dragged = false;
        }
        return true;
    }
    case QEvent::MouseMove: {
        auto *mouse = static_cast<QMouseEvent *>(event);
        if (m_pressed.isEmpty())
            return true;
        const QPoint at = mouse->globalPosition().toPoint();
        if (!m_dragged && (at - m_pressPos).manhattanLength() < 8)
            return true;
        m_dragged = true;
        // The item goes where the pointer is, at once.
        const bool down = m_layout->direction() == QBoxLayout::TopToBottom;
        const QPoint local = m_bar->mapFromGlobal(at);
        for (int to = 0; to < m_items.size(); ++to) {
            QWidget *other = m_items[to].widget;
            if (!other || m_items[to].id == m_pressed)
                continue;
            const QRect r = other->geometry();
            if (down ? (local.y() >= r.top() && local.y() <= r.bottom())
                     : (local.x() >= r.left() && local.x() <= r.right())) {
                move(m_pressed, to);
                m_layout->activate();
                break;
            }
        }
        return true;
    }
    case QEvent::MouseButtonRelease: {
        const QString id = m_pressed;
        m_pressed.clear();
        const int at = indexOf(id);
        if (at >= 0 && !m_dragged) {
            if (m_items[at].added)
                remove(id);
            else
                setHidden(id, !m_items[at].hidden);
        }
        return true;
    }
    default: return false;
    }
}

} // namespace wp
