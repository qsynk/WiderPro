#include "tools/ModifierKeys.h"

#include "app/Preferences.h"
#include "tools/ToolManager.h"
#include "widgets/OptionsForm.h"

#include <QComboBox>
#include <QCoreApplication>

namespace wp::modkeys {

namespace {

    QString tr(const char *s) { return QCoreApplication::translate("wp::ModifierKeys", s); }

    QString setting(const QString &toolId, Key key)
    {
        return QStringLiteral("modifiers/%1/%2").arg(toolId, keyId(key));
    }

} // namespace

QStringList actions(const Tool *tool)
{
    QStringList out { QStringLiteral("own"), QStringLiteral("nothing"), QStringLiteral("pan"),
        QStringLiteral("rotate"), QStringLiteral("zoom") };
    if (tool && tool->hasBrushSize())
        out << QStringLiteral("size");
    for (const char *id : { "dropper", "eraser", "brush", "select", "transform" })
        if (!tool || tool->id() != QLatin1String(id))
            out << QStringLiteral("use:") + QLatin1String(id);
    return out;
}

QString actionName(const QString &action, const ToolManager *tools)
{
    if (action == QLatin1String("own"))
        return tr("The tool's own");
    if (action == QLatin1String("nothing"))
        return tr("Nothing");
    if (action == QLatin1String("pan"))
        return tr("Move the view");
    if (action == QLatin1String("rotate"))
        return tr("Turn the view");
    if (action == QLatin1String("zoom"))
        return tr("Zoom the view");
    if (action == QLatin1String("size"))
        return tr("Change the brush size");
    const QString id = action.mid(4);
    const Tool *t = tools ? tools->tool(id) : nullptr;
    return t ? t->name() : id;
}

QString keyName(Key key)
{
    switch (key) {
    case Key::Shift:
        return tr("Shift");
    case Key::Ctrl:
#ifdef Q_OS_MACOS
        return tr("Command");
#else
        return tr("Ctrl");
#endif
    case Key::Alt:
        return tr("Alt");
    case Key::Space:
        return tr("Space");
    }
    return {};
}

QString keyId(Key key)
{
    static const char *const ids[] = { "shift", "ctrl", "alt", "space" };
    return QLatin1String(ids[int(key)]);
}

QString defaultAction(const QString &toolId, Key key)
{
    if (key == Key::Space)
        return QStringLiteral("pan");
    // The painting tools pick colours up with Alt; none of them has another use
    // for it.
    if (key == Key::Alt
        && (toolId == QLatin1String("brush") || toolId == QLatin1String("pencil") || toolId == QLatin1String("paint")))
        return QStringLiteral("use:dropper");
    return QStringLiteral("own");
}

QString action(const QString &toolId, Key key)
{
    return Preferences::instance()->value(setting(toolId, key), defaultAction(toolId, key)).toString();
}

void setAction(const QString &toolId, Key key, const QString &action)
{
    Preferences *prefs = Preferences::instance();
    if (action.isEmpty() || action == defaultAction(toolId, key))
        prefs->settings().remove(setting(toolId, key));
    else
        prefs->setValue(setting(toolId, key), action);
}

int singleKey(Qt::KeyboardModifiers modifiers)
{
    const auto held = modifiers & (Qt::ShiftModifier | Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier);
    if (held == Qt::ShiftModifier)
        return int(Key::Shift);
    if (held == Qt::ControlModifier)
        return int(Key::Ctrl);
    if (held == Qt::AltModifier)
        return int(Key::Alt);
    return -1;
}

void addOptions(const Tool *tool, QWidget *options)
{
    auto *form = qobject_cast<OptionsForm *>(options);
    if (!tool || !form || tool->category() == Tool::Category::Navigation)
        return;
    form->addSection(tr("Modifier keys"), true);
    const QStringList list = actions(tool);
    const ToolManager *tools = tool->toolManager();
    QStringList names;
    for (const QString &a : list)
        names << actionName(a, tools);
    const QString id = tool->id();
    for (int k = 0; k < kKeys; ++k) {
        const Key key = Key(k);
        form->addCombo(keyName(key), names, int(std::max<qsizetype>(0, list.indexOf(action(id, key)))),
            [id, key, list](int i) { setAction(id, key, list.value(i)); });
    }
}

} // namespace wp::modkeys
