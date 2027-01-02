#pragma once
#include <QStringList>
#include <QVector>

namespace wp::gpu {
struct Adapter {
    QString api, name, vendor, driver;
    QStringList formats;
    int maxTexture = 0;
    qint64 dedicated = -1, shared = -1; // Capacity, never free memory.
    bool software = false;
    bool compute = false; // Positive evidence only.
    QString id;
    int index = -1;
    QString description() const;
};
struct Hardware {
    QVector<Adapter> devices;
    QStringList issues;
    QString report() const;
    bool available(const QString &api, bool allowSoftware = false) const;
};
bool softwareRenderer(const QString &renderer);
Hardware detect(); // GUI thread, no active rendering.
// detect() for the canvas as the program starts. Asking the graphics driver
// loads it (more than 70 MB and ten threads where it only draws in software),
// so a computer that had no graphics chip to offer is not asked again for two
// weeks, until the system changes, or the performance settings are opened.
Hardware detectForCanvas();
void forgetGraphicsCheck(); // Ask again at the next start
}
