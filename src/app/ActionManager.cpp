#include "app/ActionManager.h"

#include "app/Preferences.h"

namespace wp {

ActionManager *ActionManager::instance()
{
    static ActionManager *mgr = new ActionManager();
    return mgr;
}

ActionManager::ActionManager() = default;

QAction *ActionManager::add(const QString &id, const QString &text, const QKeySequence &shortcut,
    const QString &category, QObject *parent)
{
    auto it = m_actions.find(id);
    if (it != m_actions.end() && it->action)
        return it->action;

    auto *a = new QAction(text, parent ? parent : this);
    a->setObjectName(id);
    Info info { id, category, shortcut, a };
    m_actions.insert(id, info);
    if (!m_order.contains(id))
        m_order << id;

    const QVariant saved = Preferences::instance()->value(QStringLiteral("shortcuts/") + id);
    a->setShortcut(saved.isValid() ? QKeySequence(saved.toString()) : shortcut);
    a->setShortcutContext(Qt::WindowShortcut);
    if (!a->shortcut().isEmpty())
        a->setToolTip(
            QStringLiteral("%1 (%2)").arg(text, a->shortcut().toString(QKeySequence::NativeText)));
    return a;
}

QAction *ActionManager::action(const QString &id) const
{
    auto it = m_actions.constFind(id);
    return it == m_actions.cend() ? nullptr : it->action.data();
}

QList<ActionManager::Info> ActionManager::all() const
{
    QList<Info> out;
    for (const QString &id : m_order) {
        auto it = m_actions.constFind(id);
        if (it != m_actions.cend() && it->action)
            out << *it;
    }
    return out;
}

void ActionManager::setShortcut(const QString &id, const QKeySequence &shortcut)
{
    auto it = m_actions.find(id);
    if (it == m_actions.end() || !it->action)
        return;
    it->action->setShortcut(shortcut);
    if (shortcut == it->defaultShortcut)
        Preferences::instance()->settings().remove(QStringLiteral("shortcuts/") + id);
    else
        Preferences::instance()->setValue(QStringLiteral("shortcuts/") + id, shortcut.toString());
    emit shortcutsChanged();
}

void ActionManager::resetShortcut(const QString &id)
{
    auto it = m_actions.find(id);
    if (it != m_actions.end())
        setShortcut(id, it->defaultShortcut);
}

void ActionManager::resetAll()
{
    for (auto it = m_actions.begin(); it != m_actions.end(); ++it)
        if (it->action)
            it->action->setShortcut(it->defaultShortcut);
    Preferences::instance()->settings().remove(QStringLiteral("shortcuts"));
    emit shortcutsChanged();
}

QString ActionManager::conflict(const QKeySequence &shortcut, const QString &exceptId) const
{
    if (shortcut.isEmpty())
        return {};
    for (auto it = m_actions.cbegin(); it != m_actions.cend(); ++it)
        if (it.key() != exceptId && it->action && it->action->shortcut() == shortcut)
            return it.key();
    return {};
}

} // namespace wp
