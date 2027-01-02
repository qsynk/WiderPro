#pragma once

#include "core/Layer.h"

#include <QColor>
#include <QImage>
#include <QTransform>

#include <optional>

namespace wp {

class Document;

namespace comic {

    // Screentone: a drawing layer that is shown as a pattern. The layer keeps
    // its grey paint; the pattern is worked out for the pixels of each picture,
    // so it stays sharp at every size and never swims.
    struct Tone {
        enum class Pattern { Dots, Lines, Crosses, Sand }; // Saved as its id
        Pattern pattern = Pattern::Dots;
        double lpi = 60; // Lines per inch
        double dpi = 350; // Of the page
        double angle = 45; // Degrees
        // 0..100: this much tone wherever there is paint. Below 0 the density
        // comes from the paint itself: black is full, white is none.
        double density = -1;
        QColor colour = Qt::black;

        double cell() const { return dpi / std::max(1.0, lpi); } // Stage pixels
        QJsonObject toJson() const;
        static Tone fromJson(const QJsonObject &o);
        static QStringList patternNames(); // For people
        static QStringList patternIds();
    };

    std::optional<Tone> toneOf(const Layer &layer);
    inline bool hasTone(const Layer &layer) { return layer.comic.contains(QLatin1String("tone")); }

    // Turns the picture of a layer into the tone. `stageToPixel` maps the stage
    // to the pixels of `image` (premultiplied ARGB).
    void applyTone(QImage &image, const Tone &tone, const QTransform &stageToPixel);

    // --- In the document ---------------------------------------------------
    // Nothing removes the tone.
    void setTone(Document &doc, Uid layer, const std::optional<Tone> &tone, const QString &mergeKey = {});
    // A new tone layer above the current one. With a selection it is filled
    // there with `grey` (0..100), ready to be seen.
    Uid addToneLayer(Document &doc, const Tone &tone, double grey = 40);

} // namespace comic
} // namespace wp
