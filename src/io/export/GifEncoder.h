#pragma once

#include <QImage>
#include <QSize>
#include <QString>
#include <QVector>

#include <array>
#include <cstdint>
#include <vector>

class QIODevice;

namespace wp::io {

// Self-contained animated GIF89a writer: median-cut quantisation, optional
// Floyd-Steinberg dithering, variable-width LZW and the Netscape loop extension.
class GifEncoder {
public:
    struct Options {
        bool loop = true; // Loop forever (otherwise play once)
        bool dither = true;
        bool transparent = false; // Index 0 is reserved; pixels with alpha < 128 map to it
        // One palette for all frames (needs the frames kept in memory until
        // finish()); otherwise every frame gets its own local palette.
        bool globalPalette = false;
        int maxColors = 256; // Including the transparent entry
    };

    GifEncoder(QIODevice *device, const QSize &size, double fps, const Options &options);

    bool addFrame(const QImage &frame);
    // Writes pending frames (global palette mode) and the trailer.
    bool finish();
    QString error() const { return m_error; }
    int frameCount() const { return m_frames; }

    using Rgb = std::array<std::uint8_t, 3>;
    // Median-cut palette of up to `colors` entries for the opaque pixels of `images`.
    static std::vector<Rgb> buildPalette(const QVector<QImage> &images, int colors);
    // Pure LZW compression of palette indices (without the GIF block framing).
    static QByteArray lzwCompress(const std::vector<std::uint8_t> &indices, int minCodeSize);

private:
    bool writeHeader(const std::vector<Rgb> *globalPalette);
    bool writeFrame(const QImage &frame, const std::vector<Rgb> &palette, bool local);
    int nextDelay();

    QIODevice *m_dev;
    QSize m_size;
    double m_fps;
    Options m_opt;
    QString m_error;
    bool m_headerWritten = false;
    bool m_finished = false;
    int m_frames = 0;
    double m_delayAcc = 0;
    int m_delayEmitted = 0;
    QVector<QImage> m_pending;
};

} // namespace wp::io
