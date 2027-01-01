#pragma once

#include <QRectF>
#include <QString>
#include <QStringList>
#include <QTransform>
#include <QVector>

namespace wp {

class Scene;

// What is being made. It decides which panels are on screen and how the pages
// of the project lie on the canvas.
enum class ProjectKind {
    Animation, // One page that moves; further pages are other timelines
    Illustration, // One picture, or several
    Webtoon, // Pages below each other without a gap: one endless strip
    Slides, // One page after the other, to explain something
};
QString projectKindId(ProjectKind kind); // For files: "webtoon"
ProjectKind projectKindFromId(const QString &id);

// A project has one or more pages. Each is a timeline with its own layers,
// size and length; Scene holds the one that is edited and keeps the others.
namespace pages {

    // The names of all pages in reading order.
    QStringList names(const Scene &scene);
    const Scene *find(const Scene &scene, const QString &name);

    // Where a page lies on the canvas while another one is edited.
    struct Place {
        QString name;
        const Scene *scene = nullptr;
        QRectF rect; // Its paper, in stage coordinates of the edited page
        QTransform toStage; // From its own stage to the one of the edited page
        bool current = false;
    };
    // All pages below each other, as wide as they are, in the middle.
    QVector<Place> strip(const Scene &scene);

} // namespace pages

} // namespace wp
