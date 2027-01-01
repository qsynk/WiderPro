#include "app/present/SlideBlocks.h"

#include "core/Document.h"
#include "core/Scene.h"
#include "core/TextSource.h"
#include "tools/inkpaint/TextTool.h"

#include <QCoreApplication>
#include <QJsonObject>
#include <QPainterPathStroker>
#include <QRegularExpression>

#include <algorithm>
#include <cmath>
#include <memory>

namespace wp::slideblocks {

namespace {

    QString tr(const char *text) { return QCoreApplication::translate("wp::SlideBlocks", text); }

    FillRegion shape(const QPainterPath &path, const ColorId &colour)
    {
        FillRegion f;
        f.uid = newUid();
        f.path = path;
        f.color = colour;
        return f;
    }

    // Words centred on `at`, as the text tool writes them, so it can edit them.
    FillRegion words(const QString &text, const QPointF &at, double size, const ColorId &colour)
    {
        TextTool writer;
        writer.settings().size = size;
        writer.settings().bold = true;
        writer.settings().align = 1;
        const QPainterPath layout = writer.layoutText(text);
        const QPointF to = at - layout.boundingRect().center();
        FillRegion f = shape(layout.translated(to), colour);
        f.textSource = QJsonObject { { "text", text }, { "family", writer.settings().family }, { "size", size },
            { "bold", true }, { "italic", false }, { "align", 1 }, { "spacing", writer.settings().lineSpacing },
            { "vertical", false }, { "ruby", false }, { "combineDigits", true } };
        typeset::setPlacement(f.textSource, QTransform::fromTranslate(to.x(), to.y()));
        return f;
    }

    // Where the middle of what the camera shows lies.
    QPointF middle(const Document &doc)
    {
        const Scene &s = doc.scene();
        return s.cameraMatrixAt(doc.currentFrame()).map(s.cameraRect().center());
    }

    // A new layer in front of everything, holding these shapes on every frame.
    void insert(Document &doc, const QString &name, const QVector<FillRegion> &fills, const QString &step)
    {
        const Scene &s = doc.scene();
        auto layer = std::make_unique<Layer>(LayerType::Drawing, name);
        layer->artMode[int(ArtLayer::Line)] = ArtMode::Vector;
        Drawing d;
        d.name = QStringLiteral("1");
        d.layer(ArtLayer::Line).fills = fills;
        layer->drawings[d.name] = d;
        layer->resizeExposure(s.frameCount);
        for (QString &cell : layer->exposure)
            cell = d.name;
        // In front of all: the first child is drawn last.
        const Uid root = doc.rootLayer()->uid;
        doc.insertLayer(std::move(layer), root, 0, step);
    }

    // The next free "Word N".
    int nextNumber(const Document &doc, const QString &word)
    {
        const QRegularExpression pattern(QStringLiteral("^%1 (\\d+)$").arg(QRegularExpression::escape(word)));
        int most = 0;
        doc.scene().forEachLayer([&](Layer *l) {
            if (const auto m = pattern.match(l->name); m.hasMatch())
                most = std::max(most, m.captured(1).toInt());
        });
        return most + 1;
    }

} // namespace

void addStep(Document &doc)
{
    const Scene &s = doc.scene();
    const int n = nextNumber(doc, tr("Step"));
    const double size = std::min(s.width, s.height) / 9.0;
    // In a row along the top, so that they do not cover one another.
    const QPointF at = middle(doc)
        + QPointF(-s.width / 2.0 + size + ((n - 1) % 6) * size * 1.4, -s.height / 2.0 + size);
    QPainterPath disc;
    disc.addEllipse(at, size / 2, size / 2);
    QColor ink = s.palettes.colorOf(doc.currentColor());
    const ColorId number = freeColor(qGray(ink.rgb()) > 150 ? QColor(Qt::black) : QColor(Qt::white));
    insert(doc, QStringLiteral("%1 %2").arg(tr("Step")).arg(n),
        { shape(disc, doc.currentColor()), words(QString::number(n), at, size * 0.55, number) }, tr("Step Number"));
}

void addArrow(Document &doc)
{
    const Scene &s = doc.scene();
    const double length = s.width / 4.0, thick = std::max(4.0, std::min(s.width, s.height) / 60.0);
    const QPointF at = middle(doc) - QPointF(length / 2, 0);
    QPainterPath arrow;
    arrow.addPolygon(QPolygonF { at + QPointF(0, -thick / 2), at + QPointF(length - thick * 3, -thick / 2),
        at + QPointF(length - thick * 3, -thick * 2), at + QPointF(length, 0),
        at + QPointF(length - thick * 3, thick * 2), at + QPointF(length - thick * 3, thick / 2),
        at + QPointF(0, thick / 2) });
    arrow.closeSubpath();
    insert(doc, QStringLiteral("%1 %2").arg(tr("Arrow")).arg(nextNumber(doc, tr("Arrow"))),
        { shape(arrow, doc.currentColor()) }, tr("Arrow"));
}

void addCaption(Document &doc)
{
    const Scene &s = doc.scene();
    const QSizeF size(s.width * 0.6, std::min(s.width, s.height) * 0.14);
    const QPointF at = middle(doc) + QPointF(0, s.height / 2.0 - size.height() * 0.9);
    QPainterPath box;
    box.addRoundedRect(QRectF(at - QPointF(size.width() / 2, size.height() / 2), size), size.height() / 5,
        size.height() / 5);
    QPainterPathStroker edge;
    edge.setWidth(std::max(2.0, size.height() / 30));
    insert(doc, QStringLiteral("%1 %2").arg(tr("Caption")).arg(nextNumber(doc, tr("Caption"))),
        { shape(box, freeColor(QColor(255, 255, 255, 235))), shape(edge.createStroke(box), freeColor(QColor(30, 30, 30))),
            words(tr("Caption"), at, size.height() * 0.4, freeColor(QColor(20, 20, 20))) },
        tr("Caption Box"));
}

void addDivider(Document &doc)
{
    const Scene &s = doc.scene();
    const QPointF at = middle(doc);
    const double w = std::max(3.0, s.width / 300.0), h = s.height * 0.9;
    QPainterPath line;
    line.addRect(QRectF(at.x() - w / 2, at.y() - h / 2, w, h));
    const double size = std::min(s.width, s.height) / 14.0;
    const double y = at.y() - s.height / 2.0 + std::min(s.width, s.height) * 0.22; // Under a row of step numbers
    const ColorId ink = freeColor(QColor(30, 30, 30));
    insert(doc, QStringLiteral("%1 %2").arg(tr("Before and after")).arg(nextNumber(doc, tr("Before and after"))),
        { shape(line, ink), words(tr("Before"), { at.x() - s.width / 4.0, y }, size, ink),
            words(tr("After"), { at.x() + s.width / 4.0, y }, size, ink) },
        tr("Before and After Divider"));
}

} // namespace wp::slideblocks
