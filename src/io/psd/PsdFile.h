#pragma once

// Adobe Photoshop PSD / PSB file format reader and writer (written from the
// Adobe Photoshop File Formats Specification). RGB and grayscale documents at
// 8 and 16 bits per channel; raw, RLE (PackBits) and ZIP channel data.

#include <QByteArray>
#include <QImage>
#include <QPoint>
#include <QRect>
#include <QString>
#include <QVector>

namespace wp::io::psd {

enum class LayerKind {
    Normal,
    GroupOpen, // Group record (comes after its children in file order)
    GroupClosed,
    GroupEnd, // "</Layer group>" bounding divider (comes before the children)
};

struct PsdLayer {
    QString name;
    QPoint pos; // Top-left in the document
    QImage image; // Format_RGBA64 (not premultiplied); null for empty layers and groups
    int opacity = 255; // 0..255
    bool visible = true;
    QByteArray blendKey = "norm"; // Four-character blend mode key
    LayerKind kind = LayerKind::Normal;
    bool clipping = false;

    QRect rect() const
    {
        return image.isNull() ? QRect(pos, QSize(0, 0)) : QRect(pos, image.size());
    }
};

struct PsdDocument {
    int width = 0;
    int height = 0;
    int depth = 8; // Bits per channel of the file: 8 or 16
    bool large = false; // PSB (version 2)
    QVector<PsdLayer> layers; // File order: bottom to top
    QImage merged; // Flattened image (RGBA64, may be null)
};

// Parses a PSD/PSB file held in memory.
bool readPsd(const QByteArray &data, PsdDocument *out, QString *error = nullptr);
bool readPsdFile(const QString &path, PsdDocument *out, QString *error = nullptr);

// Serialises a document (layers RLE compressed). Empty result on failure.
QByteArray writePsd(const PsdDocument &doc, QString *error = nullptr);
bool writePsdFile(const PsdDocument &doc, const QString &path, QString *error = nullptr);

// Compression helpers (exposed for tests).
QByteArray packBits(const uchar *src, int count);
bool unpackBits(const uchar *src, int srcLen, uchar *dst, int dstLen);

bool isPsdFile(const QByteArray &head);

} // namespace wp::io::psd
