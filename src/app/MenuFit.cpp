#include "app/MenuFit.h"

#include <QAction>
#include <QCoreApplication>
#include <QHash>
#include <QMenu>
#include <QSet>

namespace wp::menufit {

namespace {

    // Only for what moves: frames, the camera, cels and their exchange files.
    const QSet<QString> &moving()
    {
        static const QSet<QString> ids {
            "view.cameraPath", "view.lookThroughCamera", "view.cameraView", "view.onionSkin",
            "view.lightTable", "view.celReferences", "view.otherCuts", "view.clearOtherCuts",
            "view.safeAreas", "view.cameraMask", "view.grid12", "view.grid16",
            "scene.resetCamera", "scene.cameraKey", "scene.layoutTemplate", "scene.cameraFrames",
            "scene.specCheck", "shell.cutInfo",
            "drawing.new", "drawing.duplicate", "drawing.rename", "drawing.delete",
            "drawing.prevSubstitution", "drawing.nextSubstitution", "drawing.markKey",
            "drawing.markBreakdown", "drawing.markInBetween", "drawing.markNone",
            "drawing.autoColourInbetweens", "drawing.markRetake", "drawing.clearRetake",
            "file.compareVersion", "tool.scrub", "tool.camera",
            "layer.newCorrection", "layer.showCorrections", "layer.hideCorrections",
            "layer.filterCorrections", "layer.includeCorrectionsInOutput", "layer.matchLines",
            "layer.newPeg", "layer.celPlayback",
            "file.newFromMovie", "file.episodeManager", "file.reviewPackage", "file.applyReview",
            "file.exportOpenToonz", "file.exportOca", "file.exportXdts", "file.importXdts",
            "file.exportSound", "file.importSound", "file.importVideo", "file.importOpenToonz",
            "file.importOca", "file.importAnimate", "file.importSequence",
        };
        return ids;
    }

} // namespace

bool fits(const QString &commandId, ProjectKind kind)
{
    if (commandId.startsWith(QLatin1String("slides.")))
        return kind == ProjectKind::Slides;
    if (commandId == QLatin1String("file.exportStrip"))
        return kind == ProjectKind::Webtoon;
    if (kind == ProjectKind::Animation)
        return true;
    return !commandId.startsWith(QLatin1String("anim"))
        && !commandId.startsWith(QLatin1String("timeline."))
        && !commandId.startsWith(QLatin1String("timesheet.")) && !moving().contains(commandId);
}

const char *words(const QString &commandId, ProjectKind kind)
{
    if (kind == ProjectKind::Animation)
        return nullptr;
    static const QHash<QString, const char *> other {
        { "file.exportFrame",
            QT_TRANSLATE_NOOP("wp::Commands", "Export Current Page as Image...") },
        { "file.exportPsd", QT_TRANSLATE_NOOP("wp::Commands", "Export Page as Layered PSD...") },
        { "file.exportSvg",
            QT_TRANSLATE_NOOP("wp::Commands", "Export Page as SVG (Vectors Only)...") },
    };
    return other.value(commandId, nullptr);
}

bool anyFits(const QMenu *menu, ProjectKind kind)
{
    for (const QAction *a : menu->actions()) {
        if (a->isSeparator())
            continue;
        if (const QMenu *sub = a->menu()) {
            if (anyFits(sub, kind))
                return true;
            continue;
        }
        const QString id = a->property("wpCommand").toString();
        if (id.isEmpty() || fits(id, kind))
            return true;
    }
    return false;
}

void prune(QMenu *menu, ProjectKind kind, bool everything)
{
    for (QAction *a : menu->actions()) {
        const QString id = a->property("wpCommand").toString();
        if (const QMenu *sub = a->menu()) {
            // The list of recent files is filled when it opens.
            if (sub->actions().isEmpty())
                continue;
            a->setVisible(everything || anyFits(sub, kind));
        } else if (!id.isEmpty()) {
            a->setVisible(everything || fits(id, kind));
        }
    }
}

void restore(QMenu *menu)
{
    // Hidden actions would lose their shortcuts while the menu is closed.
    for (QAction *a : menu->actions())
        if (a->menu() || !a->property("wpCommand").toString().isEmpty())
            a->setVisible(true);
}

} // namespace wp::menufit
