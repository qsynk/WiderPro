#pragma once

// Reader for Clip Studio Paint (.clip) files.
//
// A .clip file is a "CSFCHUNK" container of chunks: CHNKHead, any number of
// CHNKExta (external data: zlib-compressed 256x256 pixel tiles identified by
// an "extrnlid..." name), CHNKSQLi (an embedded SQLite database that describes
// the canvas, the layer tree and where each layer's tiles live) and CHNKFoot.
// The format is undocumented; this follows public reverse-engineering notes
// and is defensive about everything: unknown tables, columns and layer kinds
// never crash the reader, they only produce warnings.

#include <QByteArray>
#include <QImage>
#include <QPoint>
#include <QString>
#include <QStringList>

#include <atomic>
#include <vector>

namespace wp::io::clip {

struct ClipLayer {
    qint64 id = 0;
    QString name;
    bool folder = false;
    bool placeholder = false; // Vector, text, 3D, filter... : no pixels imported
    QString note; // Why it is a placeholder
    bool visible = true;
    int opacity = 256; // 0..256
    int composite = 0; // CSP blend mode index
    bool clipToBelow = false;
    bool locked = false;
    bool draft = false;
    bool reference = false;
    QImage image; // ARGB32_Premultiplied, cropped to its pixels; null = empty
    QPoint pos; // Top-left in canvas pixels
    std::vector<ClipLayer> children; // Top to bottom
};

struct ClipDocument {
    int width = 0;
    int height = 0;
    double dpi = 72.0;
    double fps = 0.0; // 0 = not an animation
    int frameCount = 0; // 0 = not an animation
    ClipLayer root; // Folder holding the top-level layers
    QStringList warnings;
};

struct ClipChunkInfo {
    QByteArray tag; // 8 bytes, e.g. "CHNKSQLi"
    qint64 offset = 0; // Start of the chunk data
    qint64 size = 0;
};

// Splits the container into chunks (bounded; fails cleanly on truncation).
bool parseClipContainer(const QByteArray &data, std::vector<ClipChunkInfo> *chunks, QString *error);

// `cancel` (optional) is polled between tiles; when set the read fails with
// "cancelled". Decoding is bounded: tile inflate is capped per tile and the
// total decoded / kept pixel counts are budgeted.
bool readClipData(const QByteArray &data, ClipDocument *out, QString *error,
    const std::atomic<bool> *cancel = nullptr);
bool readClipFile(const QString &path, ClipDocument *out, QString *error,
    const std::atomic<bool> *cancel = nullptr);

// Maps a Clip Studio composite mode index to the closest WiderPro blend mode
// (int of wp::BlendMode); unmapped modes fall back to Normal.
int blendModeFromClip(int composite, bool *exact = nullptr);

} // namespace wp::io::clip
