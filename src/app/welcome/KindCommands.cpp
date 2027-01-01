// Scene > Kind of Project: what the open project is, changed later.

#include "app/CommandRegistry.h"
#include "core/Document.h"
#include "core/Scene.h"

#include <QtGlobal>

namespace {

// The submenu's name, for translation.
[[maybe_unused]] const char *const kMenu = QT_TRANSLATE_NOOP("wp::Commands", "Kind of Project");

void setKind(const wp::AppContext &c, wp::ProjectKind kind)
{
    c.doc->setProjectKind(kind);
}

bool isKind(const wp::AppContext &c, wp::ProjectKind kind)
{
    return c.doc->scene().kind == kind;
}

} // namespace

#define WP_KIND_COMMAND(id, text, order, kind)                                                               \
    WP_REGISTER_COMMAND({ id, QT_TRANSLATE_NOOP("wp::Commands", text), "Scene/Kind of Project", order, {},   \
        [](const wp::AppContext &c) { setKind(c, kind); }, {},                                               \
        [](const wp::AppContext &c) { return isKind(c, kind); } })

WP_KIND_COMMAND("scene.kind.illustration", "Illustration", 10, wp::ProjectKind::Illustration)
WP_KIND_COMMAND("scene.kind.animation", "Animation", 11, wp::ProjectKind::Animation)
WP_KIND_COMMAND("scene.kind.webtoon", "Webtoon", 12, wp::ProjectKind::Webtoon)
WP_KIND_COMMAND("scene.kind.slides", "Tutorial Slides", 13, wp::ProjectKind::Slides)
