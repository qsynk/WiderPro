#pragma once

#include "core/Document.h"
#include "widerpro_rs.h"

#include <QImage>
#include <QSize>
#include <QTransform>

#include <array>
#include <atomic>
#include <map>
#include <memory>
#include <vector>

namespace wp::trace {
enum class Scope { Current, Selection, All };
enum class Colours { Drawn, Current, Separate };
struct Settings {
    WpTraceOptions options { 1, 3, 0, 0, 0.85f, 0.5f };
    Scope scope = Scope::Current;
    Colours colours = Colours::Drawn;
    bool even = false;
};

struct Input {
    QString name;
    QPointF pivot;
    std::array<BitmapCanvas, kArtLayerCount> bitmaps;
};

// Only capture and apply access the live document. A cancelled job can
// finish independently, even after its card and document are gone.
struct Job {
    Settings settings;
    Uid source = 0;
    quint64 serial = 0;
    int frame = 0;
    ColorId colour = 0;
    SelectionMask selection;
    QTransform toStage;
    QVector<QString> exposure;
    std::vector<Input> inputs;
    std::atomic_bool cancelled = false;
    std::atomic_int done = 0;
    std::map<quint32, std::unique_ptr<Layer>> layers;
    QSize previewSize;
    QTransform toView;
    PaletteList palettes;
    QImage preview;
    bool run();
    bool apply(Document &doc);

private:
    bool ready = false;
};
bool available(const Document &doc);
std::shared_ptr<Job> capture(Document &doc, Settings settings, bool preview = false);
}
