#pragma once

// What ProjectContainer needs from ProjectIO: the project as JSON with the
// heavy arrays taken out. Everything else stays as ProjectIO writes it.

#include "core/Scene3D.h"
#include "io/ProjectIO.h"
#include "io/SoundIO.h"

#include <QDir>
#include <QJsonValue>

#include <vector>

class QThreadPool;

namespace wp::io::detail {

// Set for one thread while a ProjectIO function runs on it. A null member
// leaves that part in the JSON.
struct Hooks {
    Sources *soundOut = nullptr;
    const Sources *soundIn = nullptr;
    // Coordinates go here (five numbers for a stroke point, three for a path
    // element) and the JSON only says where.
    std::vector<double> *pointsOut = nullptr;
    std::vector<double> *elementsOut = nullptr;
    const std::vector<double> *pointsIn = nullptr;
    const std::vector<double> *elementsIn = nullptr;
    // Stands in for a whole drawing.
    std::function<QJsonValue(const Drawing &)> drawingOut;
    std::function<Drawing(const QJsonObject &)> drawingIn;
    // Stands in for the contents of a 3D scene.
    std::function<QJsonObject(const Scene3D &)> spaceOut;
    std::function<std::shared_ptr<Scene3D>(const QJsonObject &)> spaceIn;
    // Pictures become tokens that are collected, or tokens are read back.
    EmbeddedImages *imagesOut = nullptr;
    const EmbeddedImages *imagesIn = nullptr;
};

class ScopedHooks {
public:
    explicit ScopedHooks(const Hooks &hooks);
    ~ScopedHooks();
    ScopedHooks(const ScopedHooks &) = delete;
    ScopedHooks &operator=(const ScopedHooks &) = delete;

private:
    const Hooks *m_before;
    EmbeddedImages *m_imagesOut;
    const EmbeddedImages *m_imagesIn;
};

// Links inside the project folder are saved relative to it.
void mapSources(QJsonObject &scene, const QDir &dir, bool saving);
// Worker threads for coding: leaves a core for the interface.
QThreadPool *codecPool();

} // namespace wp::io::detail
