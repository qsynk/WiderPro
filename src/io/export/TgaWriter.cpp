#include "io/export/TgaWriter.h"

#include <QCoreApplication>
#include <QSaveFile>

#include <algorithm>
#include <cstring>

namespace wp::io {

namespace {

QString tr(const char *s)
{
    return QCoreApplication::translate("wp::io::Tga", s);
}

void put16(QByteArray &b, int v)
{
    b.append(char(v & 0xFF));
    b.append(char((v >> 8) & 0xFF));
}

// One scanline as BGR(A) bytes from straight-alpha ARGB32 pixels.
void packRow(const QRgb *src, int width, bool alpha, char *dst)
{
    for (int x = 0; x < width; ++x) {
        const QRgb p = src[x];
        *dst++ = char(qBlue(p));
        *dst++ = char(qGreen(p));
        *dst++ = char(qRed(p));
        if (alpha)
            *dst++ = char(qAlpha(p));
    }
}

void rleRow(const QByteArray &row, int width, int bpp, QByteArray &out)
{
    const char *d = row.constData();
    int x = 0;
    auto same = [&](int a, int b) { return std::memcmp(d + a * bpp, d + b * bpp, size_t(bpp)) == 0; };
    while (x < width) {
        int run = 1;
        while (x + run < width && run < 128 && same(x, x + run))
            ++run;
        if (run >= 2) {
            out.append(char(0x80 | (run - 1)));
            out.append(d + x * bpp, bpp);
            x += run;
            continue;
        }
        // Raw packet: until a repeat of two or more starts, at most 128 pixels.
        int n = 1;
        while (x + n < width && n < 128 && !(x + n + 1 < width && same(x + n, x + n + 1)))
            ++n;
        out.append(char(n - 1));
        out.append(d + x * bpp, n * bpp);
        x += n;
    }
}

} // namespace

QByteArray encodeTga(const QImage &image, bool rle, bool withAlpha)
{
    if (image.isNull() || image.width() > 65535 || image.height() > 65535
        || qint64(image.width()) * image.height() > (qint64(1) << 28))
        return {};
    const QImage img = image.convertToFormat(QImage::Format_ARGB32); // Straight alpha
    const int w = img.width(), h = img.height();
    const int bpp = withAlpha ? 4 : 3;

    QByteArray out;
    out.reserve(kTgaHeaderSize + qsizetype(w) * h * bpp + kTgaFooterSize);
    out.append(char(0)); // ID length
    out.append(char(0)); // No colour map
    out.append(char(rle ? 10 : 2)); // Image type
    out.append(QByteArray(5, '\0')); // Colour map specification
    put16(out, 0); // X origin
    put16(out, 0); // Y origin
    put16(out, w);
    put16(out, h);
    out.append(char(bpp * 8));
    out.append(char((withAlpha ? 8 : 0) | 0x20)); // Alpha bits, top-left origin

    QByteArray row(w * bpp, '\0');
    for (int y = 0; y < h; ++y) {
        packRow(reinterpret_cast<const QRgb *>(img.constScanLine(y)), w, withAlpha, row.data());
        if (rle)
            rleRow(row, w, bpp, out);
        else
            out.append(row);
    }
    out.append(QByteArray(4, '\0')); // Extension area offset
    out.append(QByteArray(4, '\0')); // Developer directory offset
    out.append("TRUEVISION-XFILE.", 17);
    out.append(char(0));
    return out;
}

bool writeTga(const QImage &image, const QString &path, bool rle, bool withAlpha, QString *error)
{
    const QByteArray data = encodeTga(image, rle, withAlpha);
    if (data.isEmpty()) {
        if (error)
            *error = tr("The image is empty or too large for TGA.");
        return false;
    }
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly) || f.write(data) != data.size() || !f.commit()) {
        if (error)
            *error = tr("Could not write %1").arg(path);
        return false;
    }
    return true;
}

QImage decodeTga(const QByteArray &data, QString *error)
{
    auto fail = [&](const char *msg) {
        if (error)
            *error = tr(msg);
        return QImage();
    };
    if (data.size() < kTgaHeaderSize)
        return fail("The TGA file is truncated.");
    const auto *b = reinterpret_cast<const uchar *>(data.constData());
    const int idLen = b[0], cmapType = b[1], type = b[2];
    const int cmapLen = b[5] | (b[6] << 8), cmapBits = b[7];
    const int w = b[12] | (b[13] << 8), h = b[14] | (b[15] << 8);
    const int bits = b[16], desc = b[17];
    if ((type != 2 && type != 10) || (bits != 24 && bits != 32))
        return fail("Unsupported TGA type (only 24/32-bit true colour).");
    if (w <= 0 || h <= 0 || w > 65535 || h > 65535 || qint64(w) * h > (qint64(1) << 28))
        return fail("The TGA image size is not supported.");
    const qint64 cmapBytes = cmapType ? qint64(cmapLen) * ((cmapBits + 7) / 8) : 0;
    qint64 pos = kTgaHeaderSize + idLen + cmapBytes;
    if (pos > data.size())
        return fail("The TGA file is truncated.");
    const int bpp = bits / 8;
    QImage img(w, h, QImage::Format_ARGB32);
    if (img.isNull())
        return fail("Not enough memory for the TGA image.");
    const bool topDown = desc & 0x20, rightToLeft = desc & 0x10;
    const uchar *end = b + data.size();
    const uchar *p = b + pos;
    const qint64 total = qint64(w) * h;
    qint64 done = 0;
    auto store = [&](qint64 index, const uchar *px) {
        const int y = int(index / w), x = int(index % w);
        const int row = topDown ? y : h - 1 - y;
        const int col = rightToLeft ? w - 1 - x : x;
        QRgb *line = reinterpret_cast<QRgb *>(img.scanLine(row));
        line[col] = qRgba(px[2], px[1], px[0], bpp == 4 ? px[3] : 255);
    };
    while (done < total) {
        if (type == 2) {
            if (p + bpp > end)
                return fail("The TGA file is truncated.");
            store(done++, p);
            p += bpp;
        } else {
            if (p >= end)
                return fail("The TGA file is truncated.");
            const int hdr = *p++;
            const int count = (hdr & 0x7F) + 1;
            if (done + count > total)
                return fail("The TGA pixel data is corrupt.");
            if (hdr & 0x80) {
                if (p + bpp > end)
                    return fail("The TGA file is truncated.");
                for (int i = 0; i < count; ++i)
                    store(done++, p);
                p += bpp;
            } else {
                if (p + qint64(count) * bpp > end)
                    return fail("The TGA file is truncated.");
                for (int i = 0; i < count; ++i, p += bpp)
                    store(done++, p);
            }
        }
    }
    return img;
}

} // namespace wp::io
