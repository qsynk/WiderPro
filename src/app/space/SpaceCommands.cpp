// Insert > 3D, and what else of the 3D work is in the menus.

#include "app/CommandRegistry.h"
#include "app/space/SpaceInsert.h"
#include "tools/ToolManager.h"

#include <QCoreApplication>
#include <QFileDialog>
#include <QFileInfo>
#include <QInputDialog>
#include <QMainWindow>
#include <QSettings>

namespace wp {

namespace {

    QString tr3d(const char *text) { return QCoreApplication::translate("wp::Space", text); }

    void add(const AppContext &ctx, const char *kind)
    {
        QString error;
        if (space::insertShape(*ctx.doc, QLatin1String(kind), &error))
            space::openSpace(ctx);
        else if (ctx.tools)
            emit ctx.tools->message(error, 5000);
    }

    void addText(const AppContext &ctx)
    {
        bool ok = false;
        const QString text = QInputDialog::getText(ctx.window, tr3d("3D Text"), tr3d("Text"),
            QLineEdit::Normal, {}, &ok);
        if (!ok || text.trimmed().isEmpty())
            return;
        QString error;
        if (space::insertText(*ctx.doc, text, 0.5, &error))
            space::openSpace(ctx);
        else if (ctx.tools)
            emit ctx.tools->message(error, 5000);
    }

    void addFile(const AppContext &ctx)
    {
        QSettings settings;
        const QString folder = settings.value(QStringLiteral("space/modelFolder")).toString();
        const QStringList paths = QFileDialog::getOpenFileNames(
            ctx.window, tr3d("Add 3D Model"), folder, space::modelFilter());
        if (paths.isEmpty())
            return;
        settings.setValue(
            QStringLiteral("space/modelFolder"), QFileInfo(paths.first()).absolutePath());
        space::openSpace(ctx);
        space::importModels(ctx, paths);
    }

} // namespace

#define WP_ADD(id, label, order, kind, icon)                                                       \
    WP_REGISTER_COMMAND({ id, label, "Insert/3D", order, {},                                       \
        [](const AppContext &c) { add(c, kind); }, {}, {}, icon })

WP_ADD("insert.3d.mannequin", QT_TRANSLATE_NOOP("wp::Commands", "&Mannequin"), 10, "mannequin",
    "space/figure")
WP_ADD("insert.3d.hand", QT_TRANSLATE_NOOP("wp::Commands", "&Hand"), 20, "hand", "space/hand")
WP_ADD("insert.3d.cube", QT_TRANSLATE_NOOP("wp::Commands", "&Cube"), 110, "cube", "space/cube")
WP_ADD("insert.3d.sphere", QT_TRANSLATE_NOOP("wp::Commands", "&Ball"), 120, "sphere", "space/ball")
WP_ADD("insert.3d.cylinder", QT_TRANSLATE_NOOP("wp::Commands", "C&ylinder"), 130, "cylinder",
    "space/cylinder")
WP_ADD("insert.3d.cone", QT_TRANSLATE_NOOP("wp::Commands", "Co&ne"), 140, "cone", "space/cone")
WP_ADD("insert.3d.plane", QT_TRANSLATE_NOOP("wp::Commands", "&Floor"), 150, "plane", "space/floor")
WP_ADD("insert.3d.torus", QT_TRANSLATE_NOOP("wp::Commands", "&Ring"), 160, "torus", "space/ring")
WP_ADD("insert.3d.capsule", QT_TRANSLATE_NOOP("wp::Commands", "Ca&psule"), 170, "capsule",
    "space/capsule")
WP_ADD("insert.3d.stairs", QT_TRANSLATE_NOOP("wp::Commands", "&Stairs"), 180, "stairs",
    "space/stairs")
WP_ADD("insert.3d.arch", QT_TRANSLATE_NOOP("wp::Commands", "&Arch"), 190, "arch", "space/arch")
WP_REGISTER_COMMAND({ "insert.3d.text", QT_TRANSLATE_NOOP("wp::Commands", "3D &Text..."),
    "Insert/3D", 210, {}, [](const AppContext &c) { addText(c); }, {}, {}, "space/text" })
WP_REGISTER_COMMAND({ "insert.3d.file", QT_TRANSLATE_NOOP("wp::Commands", "Model from &File..."),
    "Insert/3D", 220, {}, [](const AppContext &c) { addFile(c); }, {}, {}, "space/file" })

} // namespace wp
