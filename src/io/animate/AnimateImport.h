#pragma once
#include "core/Layer.h"

#include <atomic>
#include <memory>
#include <vector>

namespace wp {
class Document;
namespace io {
    struct AnimateImport {
        QSize size;
        double fps = 0;
        int duration = 0;
        QColor background;
        QStringList warnings;
        std::vector<std::unique_ptr<Layer>> layers; // Front to back.
    };
    QString readAnimate(
        const QString &path, AnimateImport &result, const std::atomic_bool *cancel = nullptr);
    bool applyAnimate(Document &doc, AnimateImport &&result, bool retainLength = true);
}
}
