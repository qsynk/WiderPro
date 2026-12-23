#pragma once
#include <QString>
#include <QStringList>

#include <functional>
namespace wp {
class Scene;
namespace io {
    // OCA 1.3, bottom-to-top PNG paint layers. Bakes camera, parent transforms,
    // masks and opacity. No editable vectors, group effects, audio or adjustment
    // layers. Unsupported blend modes use normal. Never replaces a package.
    // `warnings` lists what the package cannot hold.
    QString exportOca(const Scene &, const QString &folder,
        const std::function<bool(int, int)> &progress = { }, QStringList *warnings = nullptr);
}
}
