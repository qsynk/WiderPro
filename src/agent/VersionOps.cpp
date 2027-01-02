#include "agent/VersionOps.h"

#include "agent/Ids.h"
#include "app/Preferences.h"
#include "core/Document.h"
#include "core/Scene.h"
#include "render/Renderer.h"

#include <QBuffer>
#include <QDateTime>
#include <QJsonArray>
#include <QRegularExpression>

#include <algorithm>

namespace wp::agent {

namespace {

    QVector<DrawingStatePtr> versions(const Document &doc)
    {
        const Layer *layer = doc.currentLayer();
        const Drawing *drawing = doc.currentDrawing();
        if (!layer || !drawing)
            return {};
        return doc.scene().history.of(layer->uid, drawing->name);
    }

} // namespace

Reply listVersions(Document &doc)
{
    if (!doc.currentLayer() || !doc.currentDrawing())
        return { QStringLiteral("no drawing on this layer and frame"), true };
    const auto list = versions(doc);
    QStringList rows { QStringLiteral("%1 %2: %3 versions, limit %4 MB a project")
                           .arg(ids::layer(doc, doc.currentLayerUid()), doc.currentDrawing()->name.left(24))
                           .arg(list.size())
                           .arg(DrawingHistory::limit() / (1024 * 1024)) };
    for (int i = 0; i < list.size() && i < 100; ++i)
        rows << QStringLiteral("%1 %2 %3kB")
                    .arg(i + 1)
                    .arg(QDateTime::fromMSecsSinceEpoch(list[i]->when).toString(Qt::ISODate))
                    .arg((list[i]->packed().size() + 1023) / 1024);
    return { rows.join(QLatin1Char('\n')), false };
}

Reply versionOperation(Document &doc, const QString &line)
{
    const auto bad = [](const QString &text) { return Reply { text, true }; };
    const QStringList w = line.simplified().split(QLatin1Char(' '));
    const QString what = w.value(1);
    const QString usage = QStringLiteral("version keep | version back N | version forget N | version limit MB");
    if (what == QLatin1String("keep") && w.size() == 2) {
        if (!doc.currentDrawing())
            return bad(QStringLiteral("no drawing on this layer and frame"));
        return history::keepCurrent(doc)
            ? Reply { QStringLiteral("ok kept"), false }
            : Reply { QStringLiteral("ok nothing new to keep"), false };
    }
    bool ok = false;
    const int n = w.value(2).toInt(&ok);
    if (w.size() != 3 || !ok)
        return bad(usage);
    if (what == QLatin1String("limit")) {
        if (n < 0 || n > 500)
            return bad(QStringLiteral("limit 0..500 MB"));
        Preferences::instance()->setValue(QStringLiteral("history/drawingMb"), n);
        DrawingHistory::setLimit(qint64(n) * 1024 * 1024);
        history::trim(doc.scene());
        return { QStringLiteral("ok"), false };
    }
    const auto list = versions(doc);
    if (n < 1 || n > list.size())
        return bad(QStringLiteral("no version %1. wp_get versions lists them").arg(n));
    if (what == QLatin1String("back")) {
        QString why;
        if (!history::putBack(doc, list[n - 1]->id, &why))
            return bad(why);
        return { QStringLiteral("ok"), false };
    }
    if (what == QLatin1String("forget")) {
        doc.scene().history.states.removeOne(list[n - 1]);
        return { QStringLiteral("ok"), false };
    }
    return bad(usage);
}

QJsonObject versionPicture(const Document &doc, int number, int size)
{
    const auto fail = [](const QString &text) {
        return QJsonObject { { "content", QJsonArray { QJsonObject { { "type", "text" }, { "text", text } } } },
            { "isError", true } };
    };
    const auto list = versions(doc);
    if (number < 1 || number > list.size())
        return fail(QStringLiteral("no version %1. wp_get versions lists them").arg(number));
    const Scene &scene = doc.scene();
    const auto drawing = list[number - 1]->drawing();
    const Layer *layer = doc.currentLayer();
    if (!drawing || !layer)
        return fail(QStringLiteral("that version is damaged"));
    const int side = std::clamp(size > 0 ? size : 512, 64, 2048);
    const QImage img = Renderer::renderThumbnail(*layer, *drawing, scene.palettes,
        QSize(scene.width, scene.height).scaled(side, side, Qt::KeepAspectRatio), Qt::white);
    QBuffer png;
    if (!png.open(QIODevice::WriteOnly) || !img.save(&png, "PNG"))
        return fail(QStringLiteral("no picture"));
    return QJsonObject { { "content",
        QJsonArray { QJsonObject { { "type", "image" }, { "mimeType", "image/png" },
            { "data", QString::fromLatin1(png.data().toBase64()) } } } } };
}

} // namespace wp::agent
