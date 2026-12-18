#pragma once
#include <QImage>

#include <atomic>

namespace wp {
class Document;
namespace filters {
    enum class Kind {
        Lens,
        Wave,
        Ripple,
        Twirl,
        Pinch,
        Polar,
        FishEye,
        Smooth,
        Lines,
        Tones,
        Sharpen,
        Unsharp,
        ContentAware
    };
    struct Settings {
        Kind kind = Kind::Lens;
        int radius = 6; // Maximum disc radius in bitmap pixels
        QImage depth; // Optional grayscale depth map, stretched to the bitmap
        int focus = 128;
        int amount = 35; // Signed percent for distortion
        int wavelength = 40;
        int factor = 2;
        int smoothing = 50;
        int threshold = 40;
        int spacing = 6;
        int strength = 100;
    };
    struct Result {
        QImage pixels;
        QString error;
        int factor = 1;
    };
    // Operates on a full bitmap, with premultiplied interpolation throughout.
    // Border samples clamp to the outer pixels. Photo output is transparent ink.
    Result process(const QImage &, const Settings &, const std::atomic_bool *cancel = nullptr);
    QString checkTarget(const Document &, Kind kind = Kind::Lens);
    bool apply(Document &, const Result &, const QString &label, Kind kind = Kind::Lens);
}
}
