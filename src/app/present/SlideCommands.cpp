// The commands of slide projects: present them, and the pieces tutorials use.

#include "app/CommandRegistry.h"
#include "app/present/PresentWindow.h"
#include "app/present/SlideBlocks.h"
#include "core/Document.h"
#include "io/export/PageExport.h"

#include <QMainWindow>

namespace wp {

namespace {

    void present(const AppContext &ctx)
    {
        if (!ctx.doc)
            return;
        auto *show = new PresentWindow(io::snapshotPages(ctx.doc->scene()), ctx.doc->currentPage(), ctx.window);
        show->setAttribute(Qt::WA_DeleteOnClose);
        show->start();
    }

    bool slides(const AppContext &ctx) { return ctx.doc && ctx.doc->scene().kind == ProjectKind::Slides; }

    bool presentable(const AppContext &ctx) { return ctx.doc && ctx.doc->scene().kind != ProjectKind::Animation; }

} // namespace

WP_REGISTER_COMMAND({ "slides.present", QT_TRANSLATE_NOOP("wp::Commands", "&Present"), "Scene/Slides", 100,
    "Shift+F5", present, presentable, {}, "actions/play" })
WP_REGISTER_COMMAND({ "slides.step", QT_TRANSLATE_NOOP("wp::Commands", "Add Step &Number"), "Scene/Slides", 200, {},
    [](const AppContext &c) { slideblocks::addStep(*c.doc); }, slides })
WP_REGISTER_COMMAND({ "slides.arrow", QT_TRANSLATE_NOOP("wp::Commands", "Add &Arrow"), "Scene/Slides", 210, {},
    [](const AppContext &c) { slideblocks::addArrow(*c.doc); }, slides })
WP_REGISTER_COMMAND({ "slides.caption", QT_TRANSLATE_NOOP("wp::Commands", "Add &Caption Box"), "Scene/Slides", 220,
    {}, [](const AppContext &c) { slideblocks::addCaption(*c.doc); }, slides })
WP_REGISTER_COMMAND({ "slides.divider", QT_TRANSLATE_NOOP("wp::Commands", "Add Before and After &Divider"),
    "Scene/Slides", 230, {}, [](const AppContext &c) { slideblocks::addDivider(*c.doc); }, slides })

} // namespace wp
