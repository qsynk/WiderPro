#pragma once
#include "Hardware.h"

#include <QImage>
#include <QTransform>
#include <QWidget>

namespace wp::gpu {
// GUI-thread API. A frame consists of presentation-ready premultiplied planes,
// in painter order. The reference scene renderer is independent of this cache.
struct Options {
    bool enabled = true;
    QString api = "Auto", device;
    int textureMiB = 0; // 0 = automatic
    int frameMiB = 0; // 0 = automatic
    bool smooth = true;
    static Options load();
};
struct Stats {
    QString active = "CPU", reason;
    qint64 uploads = 0, bytes = 0, resident = 0, hits = 0;
};
QStringList supportedApis();
QString choose(const Hardware &hardware, const Options &options, bool software = false);
class Presentation : public QWidget {
public:
    using QWidget::QWidget;
    void attach(QWidget *overlay);
    virtual bool present(
        const QList<QImage> &planes, const QTransform &transform, QColor clear, bool moving) = 0;
    virtual Stats stats() const = 0;
    virtual QImage readback() = 0;
    static Presentation *create(
        QWidget *parent, const Hardware &hardware, const Options &options, bool software = false);
};
QString diagnostic();
}
