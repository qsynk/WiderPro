#include "tools/ToolManager.h"

#include "app/ActionManager.h"
#include "app/Preferences.h"
#include "app/shell/ToolKeys.h"
#include "app/Theme.h"
#include "tools/ToolRegistry.h"

#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QKeyEvent>
#include <QShortcutEvent>

#include <algorithm>

namespace wp {

ToolManager::ToolManager(Document *doc, CanvasView *canvas, QObject *parent)
    : QObject(parent)
    , m_doc(doc)
    , m_canvas(canvas)
{
    for (const ToolRegistry::Factory &f : ToolRegistry::factories()) {
        Tool *t = f();
        if (!t)
            continue;
        if (tool(t->id())) { // Duplicate id: keep the first
            delete t;
            continue;
        }
        t->setParent(this);
        t->setContext(doc, canvas, this);
        m_tools.push_back(t);
    }
    std::stable_sort(m_tools.begin(), m_tools.end(), [](Tool *a, Tool *b) {
        if (a->category() != b->category())
            return int(a->category()) < int(b->category());
        return a->order() < b->order();
    });
    qApp->installEventFilter(this);
}

ToolManager::~ToolManager()
{
    qApp->removeEventFilter(this);
}

Tool *ToolManager::tool(const QString &id) const
{
    for (Tool *t : m_tools)
        if (t->id() == id)
            return t;
    return nullptr;
}

void ToolManager::setCurrentTool(const QString &id)
{
    if (Tool *t = tool(id))
        setCurrentTool(t);
}

void ToolManager::setCurrentTool(Tool *t)
{
    if (!t || t == m_current)
        return;
    if (m_current) {
        // deactivate() first: tools such as Text and Polyline commit pending work there.
        // cancel() afterwards clears whatever is left (e.g. a stroke in progress).
        m_current->deactivate();
        m_current->cancel();
        m_previous = m_current;
    }
    m_current = t;
    m_current->activate();
    for (auto it = m_actions.begin(); it != m_actions.end(); ++it)
        it.value()->setChecked(it.key() == t->id());
    emit currentToolChanged(t);
}

void ToolManager::createActions(QObject *actionParent)
{
    auto *group = new QActionGroup(actionParent);
    group->setExclusive(true);
    for (Tool *t : m_tools) {
        QAction *a = ActionManager::instance()->add(QStringLiteral("tool.") + t->id(), t->name(),
            t->defaultShortcut(), tr("Tools"), actionParent);
        a->setCheckable(true);
        a->setIcon(icon(t->iconName()));
        QString tip = t->name();
        if (!a->shortcut().isEmpty())
            tip += QStringLiteral("  (%1)").arg(a->shortcut().toString(QKeySequence::NativeText));
        if (!t->description().isEmpty())
            tip += QStringLiteral("\n") + t->description();
        a->setToolTip(tip);
        a->setStatusTip(t->description());
        group->addAction(a);
        const QString id = t->id();
        connect(a, &QAction::triggered, this, [this, id]() { activateFromShortcut(id); });
        m_actions.insert(id, a);
        if (t == m_current)
            a->setChecked(true);
    }
}

QAction *ToolManager::actionFor(const QString &id) const
{
    return m_actions.value(id);
}

void ToolManager::activateFromShortcut(const QString &id)
{
    Tool *before = m_current;
    // The key of the tool that is already chosen, pressed again.
    const bool pressed = m_keyPressTimer.isValid() && m_keyPressTimer.elapsed() < 250;
    if (before && before->id() == id && pressed) {
        const QString next = toolAfterRepeat(id, m_previous ? m_previous->id() : QString(),
            [this](const QString &other) { return tool(other) != nullptr; });
        if (next != id) {
            setCurrentTool(next);
            return;
        }
    }
    setCurrentTool(id);
    // Remember for spring-loading if this came from a key press.
    QAction *a = m_actions.value(id);
    // Only when the tool was reached by actually pressing its key (not a toolbar click).
    if (a && !a->shortcut().isEmpty() && m_keyPressTimer.isValid() && m_keyPressTimer.elapsed() < 250
        && a->shortcut().count() > 0 && m_lastKeyPress == a->shortcut()[0].key()) {
        m_springTool = id;
        m_springReturn = before;
        m_springKey = a->shortcut();
        m_springTimer.start();
    }
}

bool ToolManager::eventFilter(QObject *watched, QEvent *event)
{
    // One key given to several tools: each press goes to the next of them.
    if (event->type() == QEvent::Shortcut) {
        auto *se = static_cast<QShortcutEvent *>(event);
        if (se->isAmbiguous()) {
            if (const QString next = nextToolForKey(se->key(), m_current ? m_current->id() : QString());
                !next.isEmpty()) {
                setCurrentTool(next);
                return true;
            }
        }
    }
    if (event->type() == QEvent::ShortcutOverride || event->type() == QEvent::KeyPress) {
        auto *ke = static_cast<QKeyEvent *>(event);
        if (!ke->isAutoRepeat()) {
            m_lastKeyPress = ke->key();
            m_keyPressTimer.start();
        }
    }
    if (event->type() == QEvent::KeyRelease && !m_springTool.isEmpty()) {
        auto *ke = static_cast<QKeyEvent *>(event);
        if (!ke->isAutoRepeat() && m_springKey.count() > 0) {
            const int key = m_springKey[0].key();
            if (ke->key() == key) {
                // A chord is a modifier beyond the shortcut's own: releasing
                // the B of Alt+B while Alt is still held is a plain release.
                const Qt::KeyboardModifiers chordMods
                    = Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier;
                const Qt::KeyboardModifiers extra
                    = ke->modifiers() & chordMods & ~m_springKey[0].keyboardModifiers();
                const bool plain = extra == Qt::NoModifier;
                const bool held = plain && m_springTimer.isValid() && m_springTimer.elapsed() > springHoldMs();
                const QString id = m_springTool;
                m_springTool.clear();
                if (held && m_springReturn && m_current && m_current->id() == id)
                    setCurrentTool(m_springReturn);
            }
        }
    }
    return QObject::eventFilter(watched, event);
}

void ToolManager::saveSettings()
{
    QSettings s(QSettings::IniFormat, QSettings::UserScope, QStringLiteral("qsynk"),
        QStringLiteral("WiderPro"));
    for (Tool *t : m_tools) {
        s.beginGroup(QStringLiteral("tools/") + t->id());
        t->saveSettings(s);
        s.endGroup();
    }
    if (m_current)
        s.setValue("tools/current", m_current->id());
}

void ToolManager::loadSettings()
{
    QSettings s(QSettings::IniFormat, QSettings::UserScope, QStringLiteral("qsynk"),
        QStringLiteral("WiderPro"));
    for (Tool *t : m_tools) {
        s.beginGroup(QStringLiteral("tools/") + t->id());
        t->loadSettings(s);
        s.endGroup();
    }
    const QString current = s.value("tools/current", "brush").toString();
    if (tool(current))
        setCurrentTool(current);
    else if (!m_tools.isEmpty())
        setCurrentTool(m_tools.first());
}

} // namespace wp
