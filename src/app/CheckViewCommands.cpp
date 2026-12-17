// View > Check Views (roadmap G123): OpenToonz-style paint check render modes.
// They only change how the canvas is drawn (ViewOptions::checkView), never the
// document.

#include "app/CommandRegistry.h"
#include "core/Document.h"

namespace {

using wp::AppContext;
using wp::CheckView;

void setCheck(const AppContext &c, CheckView mode)
{
    if (!c.doc)
        return;
    wp::ViewOptions v = c.doc->viewOptions();
    // Choosing the active mode again switches the check off.
    v.checkView = v.checkView == mode ? CheckView::None : mode;
    c.doc->setViewOptions(v);
}

bool isCheck(const AppContext &c, CheckView mode)
{
    return c.doc && c.doc->viewOptions().checkView == mode;
}

} // namespace

#define WP_CHECK_COMMAND(ID, TEXT, ORDER, MODE)                                                    \
    WP_REGISTER_COMMAND({ ID, QT_TRANSLATE_NOOP("wp::Commands", TEXT), "View/Check Views", ORDER,  \
        {}, [](const AppContext &c) { setCheck(c, MODE); }, {},                                    \
        [](const AppContext &c) { return isCheck(c, MODE); } })

WP_CHECK_COMMAND("view.check.gap", "Gap Check", 400, CheckView::Gap)
WP_CHECK_COMMAND("view.check.fill", "Fill Check", 401, CheckView::Fill)
WP_CHECK_COMMAND("view.check.ink", "Ink Check", 402, CheckView::Ink)
WP_CHECK_COMMAND("view.check.paint", "Paint Check", 403, CheckView::Paint)
WP_CHECK_COMMAND("view.check.transparency", "Transparency Check", 404, CheckView::Transparency)
WP_CHECK_COMMAND("view.check.black", "Black Background", 405, CheckView::BlackBackground)
