#pragma once

#include "core/Scene.h"
#include "core/Selection.h"
#include "core/ViewOptions.h"

#include <QImage>
#include <QString>
#include <QUndoStack>
#include <QVector>

#include <memory>

namespace wp {

// An open project that is not in front: its pages, its history, and where one
// was in it. Document::exchange() puts one in front and hands back the other;
// nothing is copied or written for it.
struct ProjectSession {
    ProjectSession() = default;
    ProjectSession(const ProjectSession &) = delete;
    ProjectSession &operator=(const ProjectSession &) = delete;
    ~ProjectSession()
    {
        undo.reset(); // Its steps may point into the scene
    }

    bool isModified() const { return undo && !undo->isClean(); }

    std::unique_ptr<Scene> scene;
    std::unique_ptr<QUndoStack> undo;
    QString path;

    int frame = 0;
    Uid layer = 0;
    ArtLayer artLayer = ArtLayer::Line;
    Uid subLayer = 0;
    QVector<Uid> layerSelection;
    int cellsFrom = -1, cellsTo = -1;
    QVector<Uid> cellLayers;
    SelectionMask selection;
    ColorId colour = 0, second = 0;
    Uid soloLayer = 0;
    QVector<Uid> soloAlso;
    QImage previousCut, nextCut;
};

} // namespace wp
