// Brush presets stored as text inside a PNG picture (.kpp): an XML list of
// settings, with the tip computed, named or embedded.

#include "io/brushes/BrushImport.h"

#include <QBuffer>
#include <QCoreApplication>
#include <QImageReader>
#include <QXmlStreamReader>

#include <algorithm>
#include <cmath>

namespace wp {

namespace {
    QString tr(const char *text) { return QCoreApplication::translate("wp::Kpp", text); }
}

BrushImport readKpp(const QByteArray &data, const QString &fallbackName, const BrushFiles &beside)
{
    BrushImport out;
    QByteArray copy = data;
    QBuffer buffer(&copy);
    buffer.open(QIODevice::ReadOnly);
    QImageReader reader(&buffer, "png");
    const QString text = reader.text(QStringLiteral("preset"));
    if (text.isEmpty() || text.size() > 16 * 1024 * 1024) {
        out.error = tr("\"%1\" holds no brush settings.").arg(fallbackName);
        return out;
    }
    QString name, engine, definition;
    QHash<QString, QString> params;
    BrushFiles files = beside;
    QXmlStreamReader xml(text);
    int items = 0;
    while (!xml.atEnd() && ++items < 20000) {
        if (xml.readNext() != QXmlStreamReader::StartElement)
            continue;
        const auto attributes = xml.attributes();
        if (xml.name() == QLatin1String("Preset")) {
            name = attributes.value(QLatin1String("name")).toString();
            engine = attributes.value(QLatin1String("paintopid")).toString();
        } else if (xml.name() == QLatin1String("param")) {
            const QString key = attributes.value(QLatin1String("name")).toString();
            params.insert(key, xml.readElementText(QXmlStreamReader::IncludeChildElements));
        } else if (xml.name() == QLatin1String("resource")) {
            const QString file = attributes.value(QLatin1String("filename")).toString().toLower();
            const QByteArray bytes = QByteArray::fromBase64(xml.readElementText().toLatin1());
            if (!file.isEmpty() && files.size() < 64)
                files.insert(file, bytes);
        }
    }
    if (params.isEmpty()) {
        out.error = tr("\"%1\" holds no brush settings.").arg(fallbackName);
        return out;
    }

    BrushPreset p = BrushPreset::defaultPen();
    p.id.clear();
    p.group = QString::fromLatin1(brushgroup::Decoration);
    QString shown = name.isEmpty() ? fallbackName : name;
    p.name = shown.replace(QLatin1Char('_'), QLatin1Char(' ')).trimmed().left(100);
    auto number = [](const QString &s, double plain) {
        bool ok = false;
        const double v = s.toDouble(&ok);
        return ok && std::isfinite(v) ? v : plain;
    };
    p.opacity = std::clamp(number(params.value(QStringLiteral("OpacityValue")), 1.0), 0.01, 1.0);
    p.flow = std::clamp(number(params.value(QStringLiteral("FlowValue")), 1.0), 0.01, 1.0);
    if (params.value(QStringLiteral("CompositeOp")) == QLatin1String("erase")
        || params.value(QStringLiteral("EraserMode")) == QLatin1String("true"))
        p.blend = BrushBlend::Erase;
    else if (engine.contains(QLatin1String("smudge")))
        p.blend = BrushBlend::Smudge, p.mixing = 0.5;

    QXmlStreamReader tip(params.value(QStringLiteral("brush_definition")));
    while (!tip.atEnd()) {
        if (tip.readNext() != QXmlStreamReader::StartElement)
            continue;
        const auto a = tip.attributes();
        auto attribute = [&](const char *key, double plain) {
            return number(a.value(QLatin1String(key)).toString(), plain);
        };
        if (tip.name() == QLatin1String("Brush")) {
            p.spacing = std::clamp(attribute("spacing", 0.1), 0.02, 10.0);
            p.tip.angle = std::clamp(attribute("angle", 0.0) * 180.0 / 3.14159265358979323846, -180.0, 180.0);
            const QString file = a.value(QLatin1String("filename")).toString().toLower();
            if (!file.isEmpty()) {
                const QByteArray bytes = files.value(file);
                BrushImport made;
                if (file.endsWith(QLatin1String(".gbr")))
                    made = readGbr(bytes, p.name);
                else if (file.endsWith(QLatin1String(".gih")))
                    made = readGih(bytes, p.name);
                QImage shape;
                if (!made.brushes.isEmpty()) {
                    shape = made.brushes.first().tip.image;
                    p.tip.moreImages = made.brushes.first().tip.moreImages;
                    p.tip.pick = made.brushes.first().tip.pick;
                } else {
                    shape = decodeBrushPicture(bytes);
                }
                if (shape.isNull()) {
                    out.note(tr("The tip picture \"%1\" is not in the file; a round tip is used.").arg(file));
                } else {
                    p.tip.shape = BrushTip::Shape::Image;
                    p.tip.image = shape;
                    p.size = std::clamp(std::max(shape.width(), shape.height()) * attribute("scale", 1.0), 1.0,
                        1000.0);
                }
            }
        } else if (tip.name() == QLatin1String("MaskGenerator")) {
            p.size = std::clamp(attribute("diameter", p.size), 1.0, 1000.0);
            p.tip.roundness = std::clamp(attribute("ratio", 1.0), 0.05, 1.0);
            p.tip.hardness = std::clamp(attribute("hfade", 0.2), 0.0, 1.0);
        }
    }
    out.note(tr("From this kind of file the tip, size, spacing, opacity and flow are read; "
                "its sensor curves and textures have no counterpart yet."));
    out.brushes.push_back(p);
    return out;
}

} // namespace wp
