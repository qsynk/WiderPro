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
}
