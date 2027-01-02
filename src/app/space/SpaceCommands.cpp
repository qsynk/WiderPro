// Insert > 3D, and what else of the 3D work is in the menus.

#include "app/CommandRegistry.h"
#include "app/space/SpaceDoc.h"
#include "app/space/SpaceFromDrawing.h"
#include "app/space/SpaceInsert.h"
#include "core/Document.h"
#include "core/Scene.h"
#include "tools/ToolManager.h"

#include <QApplication>
#include <QCoreApplication>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QInputDialog>
#include <QMainWindow>
#include <QPointer>
#include <QThread>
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

    // The scene as it stands, or only the object chosen in it, as a file that
    // other programs read. Written on a thread: pictures take a while.
    void exportModel(const AppContext &ctx)
    {
        const Layer *l = ctx.doc->scene().findLayer(space::activeLayer(*ctx.doc));
        if (!l)
            return;
        const auto scene = space::posed(*l, ctx.doc->currentFrame());
        QSettings settings;
        const QString folder = settings.value(QStringLiteral("space/modelFolder")).toString();
        QString filter;
        const QString whole = tr3d("GLB with textures and bones (*.glb)"), obj = tr3d("OBJ with textures (*.obj)"),
                      stl = tr3d("STL, shapes only (*.stl)");
        QString path = QFileDialog::getSaveFileName(ctx.window, tr3d("Export 3D Model"),
            QDir(folder).filePath(QStringLiteral("scene.glb")), QStringList { whole, obj, stl }.join(QStringLiteral(";;")),
            &filter);
        if (path.isEmpty())
            return;
        if (QFileInfo(path).suffix().isEmpty())
            path += filter == obj ? QStringLiteral(".obj") : filter == stl ? QStringLiteral(".stl") : QStringLiteral(".glb");
        settings.setValue(QStringLiteral("space/modelFolder"), QFileInfo(path).absolutePath());
        const QPointer<ToolManager> tools = ctx.tools;
        auto error = std::make_shared<QString>();
        QThread *thread = QThread::create([scene, path, error] { scene->exportModel(path, {}, nullptr, error.get()); });
        QObject::connect(thread, &QThread::finished, qApp, [thread, tools, path, error] {
            thread->deleteLater();
            if (tools)
                emit tools->message(error->isEmpty() ? tr3d("Written: %1").arg(QFileInfo(path).fileName()) : *error, 5000);
        });
        thread->start();
    }

    void fromDrawing(const AppContext &ctx, bool round)
    {
        QString error;
        const int made = round ? space::turnDrawing(*ctx.doc, &error) : space::pullDrawing(*ctx.doc, 0, &error);
        if (made)
            space::openSpace(ctx);
        if (ctx.tools)
            emit ctx.tools->message(made ? tr3d("The drawing is hidden; the solid stands where it was.") : error, 5000);
    }

    void paintOnto(const AppContext &ctx)
    {
        QString error;
        const int painted = space::paintDrawing(*ctx.doc, &error);
        if (ctx.tools)
            emit ctx.tools->message(painted ? tr3d("Painted onto the model. Turn it to see the paint stay.") : error, 5000);
    }

    bool hasSpace(const AppContext &ctx) { return space::activeLayer(*ctx.doc) != 0; }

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
WP_REGISTER_COMMAND({ "insert.3d.pull", QT_TRANSLATE_NOOP("wp::Commands", "Drawing pulled into &Depth"),
    "Insert/3D", 230, {}, [](const AppContext &c) { fromDrawing(c, false); }, {}, {}, "space/draw" })
WP_REGISTER_COMMAND({ "insert.3d.turned", QT_TRANSLATE_NOOP("wp::Commands", "Drawing turned R&ound"),
    "Insert/3D", 240, {}, [](const AppContext &c) { fromDrawing(c, true); }, {}, {}, "space/draw" })
WP_REGISTER_COMMAND({ "insert.3d.paint", QT_TRANSLATE_NOOP("wp::Commands", "Paint Drawing onto Mo&del"),
    "Insert/3D", 305, {}, [](const AppContext &c) { paintOnto(c); }, hasSpace, {}, "space/draw" })
WP_REGISTER_COMMAND({ "insert.3d.export", QT_TRANSLATE_NOOP("wp::Commands", "E&xport 3D Model..."),
    "Insert/3D", 400, {}, [](const AppContext &c) { exportModel(c); }, hasSpace, {}, "space/file" })

} // namespace wp
