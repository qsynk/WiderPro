#include "app/shell/ToolSlots.h"

#include "app/CommandRegistry.h"
#include "app/MainWindow.h"
#include "app/Preferences.h"
#include "core/BrushLibrary.h"
#include "core/Document.h"
#include "panels/PanelRegistry.h"
#include "tools/ToolManager.h"

#include <QCoreApplication>

namespace wp {

namespace {

    QString key(int number, const char *what)
    {
        return QStringLiteral("toolSlots/%1/%2").arg(number).arg(QString::fromLatin1(what));
    }

    QVariant kept(int number, const char *what)
    {
        return Preferences::instance()->value(key(number, what));
    }

} // namespace

void storeToolSlot(int number, const Document &doc, const ToolManager &tools)
{
    const Tool *tool = tools.currentTool();
    if (!tool || number < 1 || number > kToolSlotCount)
        return;
    Preferences *prefs = Preferences::instance();
    prefs->setValue(key(number, "tool"), tool->id());
    prefs->setValue(key(number, "brush"),
        BrushLibrary::instance()->currentPresetId(tool->id(), QString()));
    prefs->setValue(key(number, "colour"), QString::number(doc.currentColor()));
    prefs->setValue(key(number, "size"), tool->hasBrushSize() ? tool->brushSize() : 0.0);
    prefs->setValue(key(number, "opacity"), tool->hasBrushOpacity() ? tool->brushOpacity() : -1.0);
}

bool recallToolSlot(int number, Document &doc, ToolManager &tools)
{
    const QString id = kept(number, "tool").toString();
    Tool *tool = id.isEmpty() ? nullptr : tools.tool(id);
    if (!tool)
        return false;
    const QString brush = kept(number, "brush").toString();
    if (BrushLibrary::instance()->preset(brush))
        BrushLibrary::instance()->setCurrentPresetId(id, brush);
    tools.setCurrentTool(id);
    // A colour of another scene's palette is not forced on this one.
    const ColorId colour = kept(number, "colour").toString().toULongLong();
    if (doc.scene().palettes.resolve(colour))
        doc.setCurrentColor(colour);
    if (const double size = kept(number, "size").toDouble(); size > 0 && tool->hasBrushSize())
        tool->setBrushSize(size);
    if (const double opacity = kept(number, "opacity").toDouble(); opacity >= 0 && tool->hasBrushOpacity())
        tool->setBrushOpacity(opacity);
    return true;
}

QString toolSlotSummary(int number, const ToolManager &tools)
{
    const Tool *tool = tools.tool(kept(number, "tool").toString());
    if (!tool)
        return {};
    QStringList parts { tool->name() };
    if (const BrushPreset *p = BrushLibrary::instance()->preset(kept(number, "brush").toString()))
        parts << p->name;
    if (const double size = kept(number, "size").toDouble(); size > 0)
        parts << QCoreApplication::translate("wp::ToolSlots", "%1 px").arg(size, 0, 'g', 3);
    return parts.join(QStringLiteral(", "));
}

namespace {

    bool registerCommands()
    {
        const auto say = [](const AppContext &c, const QString &text) {
            if (auto *window = qobject_cast<MainWindow *>(c.window))
                window->showStatus(text);
        };
        for (int n = 1; n <= kToolSlotCount; ++n) {
            static const char *const use[] = { QT_TRANSLATE_NOOP("wp::Commands", "Use Tool Slot 1"),
                QT_TRANSLATE_NOOP("wp::Commands", "Use Tool Slot 2"),
                QT_TRANSLATE_NOOP("wp::Commands", "Use Tool Slot 3"),
                QT_TRANSLATE_NOOP("wp::Commands", "Use Tool Slot 4"),
                QT_TRANSLATE_NOOP("wp::Commands", "Use Tool Slot 5"),
                QT_TRANSLATE_NOOP("wp::Commands", "Use Tool Slot 6"),
                QT_TRANSLATE_NOOP("wp::Commands", "Use Tool Slot 7"),
                QT_TRANSLATE_NOOP("wp::Commands", "Use Tool Slot 8"),
                QT_TRANSLATE_NOOP("wp::Commands", "Use Tool Slot 9") };
            static const char *const store[] = { QT_TRANSLATE_NOOP("wp::Commands", "Keep Tool in Slot 1"),
                QT_TRANSLATE_NOOP("wp::Commands", "Keep Tool in Slot 2"),
                QT_TRANSLATE_NOOP("wp::Commands", "Keep Tool in Slot 3"),
                QT_TRANSLATE_NOOP("wp::Commands", "Keep Tool in Slot 4"),
                QT_TRANSLATE_NOOP("wp::Commands", "Keep Tool in Slot 5"),
                QT_TRANSLATE_NOOP("wp::Commands", "Keep Tool in Slot 6"),
                QT_TRANSLATE_NOOP("wp::Commands", "Keep Tool in Slot 7"),
                QT_TRANSLATE_NOOP("wp::Commands", "Keep Tool in Slot 8"),
                QT_TRANSLATE_NOOP("wp::Commands", "Keep Tool in Slot 9") };
            const QString keys = QStringLiteral("Alt+Shift+%1").arg(n);
            CommandRegistry::add({ QStringLiteral("tools.useSlot%1").arg(n), use[n - 1],
                QStringLiteral("Drawing/Tool Slots"), 300 + n, ShortcutSpec(keys.toLatin1().constData()),
                [n, say](const AppContext &c) {
                    if (recallToolSlot(n, *c.doc, *c.tools))
                        say(c, toolSlotSummary(n, *c.tools));
                    else
                        say(c, QCoreApplication::translate("wp::ToolSlots",
                                   "Slot %1 is empty. Ctrl+Alt+Shift+%1 keeps the current tool in it.")
                                   .arg(n));
                } });
            CommandRegistry::add({ QStringLiteral("tools.keepSlot%1").arg(n), store[n - 1],
                QStringLiteral("Drawing/Tool Slots"), 320 + n,
                ShortcutSpec((QStringLiteral("Ctrl+") + keys).toLatin1().constData()),
                [n, say](const AppContext &c) {
                    storeToolSlot(n, *c.doc, *c.tools);
                    say(c, QCoreApplication::translate("wp::ToolSlots", "Slot %1: %2")
                               .arg(n)
                               .arg(toolSlotSummary(n, *c.tools)));
                } });
        }
        return true;
    }

    [[maybe_unused]] const bool registered = registerCommands();

} // namespace

} // namespace wp
