// Tip pictures with a small header (.gbr), and animated "pipes" of them (.gih).

#include "io/brushes/BrushImport.h"

#include <QCoreApplication>

#include <algorithm>

namespace wp {

namespace {

    QString tr(const char *text) { return QCoreApplication::translate("wp::Gbr", text); }

    struct Tip {
        QImage image;
        QString name;
        int spacing = 20; // Percent
        bool ok = false;
    };

    // One tip starting at `at`; `at` moves behind it.
    Tip readTip(const QByteArray &data, qint64 &at, qint64 &pixels)
    {
        Tip tip;
        auto u32 = [&data](qint64 p) {
            const auto *u = reinterpret_cast<const uchar *>(data.constData()) + p;
            return (quint32(u[0]) << 24) | (quint32(u[1]) << 16) | (quint32(u[2]) << 8) | u[3];
        };
        const qint64 left = data.size() - at;
        if (left < 20)
            return tip;
        const quint32 header = u32(at), version = u32(at + 4), w = u32(at + 8), h = u32(at + 12),
                      bytes = u32(at + 16);
        const quint32 fixed = version == 1 ? 20 : 28;
        if (version < 1 || version > 3 || header < fixed || header > 4096 || qint64(header) > left
            || w < 1 || h < 1 || w > quint32(brushimport::kMaxSide) || h > quint32(brushimport::kMaxSide)
            || (bytes != 1 && bytes != 4))
            return tip;
        if (version > 1) {
            if (data.mid(at + 20, 4) != "GIMP")
                return tip;
            tip.spacing = int(std::min<quint32>(u32(at + 24), 1000));
        }
        const qint64 size = qint64(w) * h * bytes;
        if (size > left - header || (pixels -= qint64(w) * h) < 0)
            return tip;
        tip.name = QString::fromUtf8(data.mid(at + fixed, header - fixed).constData()).trimmed().left(100);
        tip.image = QImage(int(w), int(h), QImage::Format_Grayscale8);
        if (tip.image.isNull())
            return tip;
        const auto *src = reinterpret_cast<const uchar *>(data.constData()) + at + header;
        for (quint32 y = 0; y < h; ++y) {
            uchar *row = tip.image.scanLine(int(y));
            for (quint32 x = 0; x < w; ++x)
                // Grey: the amount of paint. Colour: its transparency.
                row[x] = bytes == 1 ? src[qint64(y) * w + x] : src[(qint64(y) * w + x) * 4 + 3];
        }
        if (w > 1024 || h > 1024)
            tip.image = tip.image.scaled(1024, 1024, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        at += header + size;
        tip.ok = true;
        return tip;
    }

    BrushPreset preset(const Tip &tip, const QString &name)
    {
        BrushPreset p = BrushPreset::defaultPen();
        p.id.clear();
        p.name = name;
        p.group = QString::fromLatin1(brushgroup::Decoration);
        p.tip.shape = BrushTip::Shape::Image;
        p.tip.image = tip.image;
        p.spacing = std::clamp(tip.spacing / 100.0, 0.02, 10.0);
        p.size = std::clamp(double(std::max(tip.image.width(), tip.image.height())), 4.0, 500.0);
        return p;
    }

} // namespace

BrushImport readGbr(const QByteArray &data, const QString &fallbackName)
{
    BrushImport out;
    qint64 at = 0, pixels = brushimport::kMaxPixels;
    const Tip tip = readTip(data, at, pixels);
    if (!tip.ok) {
        out.error = tr("The brush tip file is damaged.");
        return out;
    }
    out.brushes.push_back(preset(tip, tip.name.isEmpty() ? fallbackName : tip.name));
    return out;
}

BrushImport readGih(const QByteArray &data, const QString &fallbackName)
{
    BrushImport out;
    const qint64 first = data.indexOf('\n');
    const qint64 second = first < 0 ? -1 : data.indexOf('\n', first + 1);
    if (second < 0 || second > 8192) {
        out.error = tr("The brush pipe file is damaged.");
        return out;
    }
    const QString name = QString::fromUtf8(data.left(first)).trimmed().left(100);
    const QByteArray parameters = data.mid(first + 1, second - first - 1);
    qint64 at = second + 1, pixels = brushimport::kMaxPixels;
    QVector<Tip> tips;
    int total = 0;
    while (at < data.size() && total < 4096) {
        const Tip tip = readTip(data, at, pixels);
        if (!tip.ok)
            break;
        ++total;
        if (tips.size() < BrushTip::kMaxImages)
            tips.push_back(tip);
    }
    if (tips.isEmpty()) {
        out.error = tr("The brush pipe file holds no tips.");
        return out;
    }
    BrushPreset p = preset(tips.first(), name.isEmpty() ? fallbackName : name);
    for (qsizetype i = 1; i < tips.size(); ++i)
        p.tip.moreImages.push_back(tips[i].image);
    if (parameters.contains("sel0:incremental"))
        p.tip.pick = BrushTip::Pick::InOrder;
    else if (parameters.contains("sel0:pressure"))
        p.tip.pick = BrushTip::Pick::Pressure;
    if (parameters.contains("sel0:angular"))
        p.tip.angleInput = PenInput::StrokeDirection;
    if (total > tips.size())
        out.note(tr("A brush keeps %1 shapes; %2 more were left out.")
                     .arg(BrushTip::kMaxImages)
                     .arg(total - tips.size()));
    out.brushes.push_back(p);
    return out;
}

} // namespace wp
