#include "OcaExport.h"

#include "app/CommandRegistry.h"
#include "core/Document.h"
#include "io/spec/SpecCheckDialog.h"
#include "render/Renderer.h"
#include "tools/inkpaint/FillOps.h"
#include "version.h"

#include <QFileDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMainWindow>
#include <QMessageBox>
#include <QProgressDialog>
#include <QTemporaryDir>

#include <cmath>
namespace wp {
namespace {
    QString mode(BlendMode blend)
    {
        switch (blend) {
        case BlendMode::Multiply:
            return "multiply";
        case BlendMode::Screen:
            return "screen";
        case BlendMode::Overlay:
            return "overlay";
        case BlendMode::Darken:
            return "darken";
        case BlendMode::Lighten:
            return "lighten";
        case BlendMode::ColorDodge:
            return "dodge";
        case BlendMode::ColorBurn:
            return "burn";
        case BlendMode::HardLight:
            return "hard_light";
        case BlendMode::SoftLight:
            return "soft_light";
        case BlendMode::Difference:
            return "difference";
        case BlendMode::Exclusion:
            return "exclusion";
        case BlendMode::Add:
            return "add";
        case BlendMode::Subtract:
            return "subtract";
        case BlendMode::Divide:
            return "divide";
        case BlendMode::Hue:
            return "hue";
        case BlendMode::Saturation:
            return "saturation";
        case BlendMode::Color:
            return "color";
        default:
            return "normal";
        }
    }
    bool excluded(Layer *l)
    {
        for (; l; l = l->parent)
            if (l->draft || l->selectionStore
                || (l->correction && !Scene::includeCorrectionsInOutput()))
                return true;
        return false;
    }
}
QString io::exportOca(
    const Scene &s, const QString &folder, const std::function<bool(int, int)> &progress)
{
    auto layers = s.outputDrawingLayers();
    layers.removeIf(excluded);
    if (layers.empty() || s.frameCount < 1 || s.width < 1 || s.height < 1 || !std::isfinite(s.fps)
        || s.fps <= 0 || qint64(s.width) * s.height > 64000000
        || layers.size() * qint64(s.frameCount) > 10000000)
        return QObject::tr(
            "Check drawing layers, frame rate and size (64 MP and ten million cells maximum).");
    QFileInfo dest(folder);
    if (folder.isEmpty() || dest.exists())
        return QObject::tr("Choose a new OCA package name.");
    QTemporaryDir tmp(dest.dir().filePath(".oca-XXXXXX"));
    if (!tmp.isValid() || !QDir(tmp.path()).mkdir("frames"))
        return QObject::tr("Cannot create OCA package.");
    const auto bg = s.backgroundColor;
    QJsonObject root { { "ocaVersion", "1.3.0" }, { "originApp", "WiderPro" },
        { "originAppVersion", WIDERPRO_VERSION }, { "name", s.name }, { "width", s.width },
        { "height", s.height }, { "frameRate", s.fps }, { "startTime", 0 },
        { "endTime", s.frameCount }, { "colorDepth", "U8" },
        { "backgroundColor", QJsonArray { bg.redF(), bg.greenF(), bg.blueF(), bg.alphaF() } } };
    QJsonArray stack;
    QJsonArray center { s.width / 2.0, s.height / 2.0 };
    int total = s.frameCount * layers.size();
    Renderer::Options options;
    options.output = true;
    options.ignoreVisibility = true;
    for (auto it = layers.crbegin(); it != layers.crend(); ++it) {
        const auto *l = *it;
        const auto id = QString("L%1").arg(stack.size() + 1);
        QJsonArray frames;
        QImage previous;
        for (int f = 0; f < s.frameCount; ++f) {
            if (progress && !progress(stack.size() * s.frameCount + f, total))
                return QObject::tr("Cancelled");
            const auto *d = l->drawingAt(l->sourceFrame(f));
            QImage image;
            if (d) {
                image = QImage(s.width, s.height, QImage::Format_ARGB32_Premultiplied);
                if (image.isNull())
                    return QObject::tr("Insufficient memory for OCA frame.");
                image.fill(Qt::transparent);
                QPainter painter(&image);
                painter.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
                painter.setTransform(s.cameraToOutput(f));
                Renderer::drawLayer(painter, s, *l, f, options);
            }
            // A held drawing may move. Only combine consecutive identical frames
            // of the same exposure after applying camera and animation channels.
            if (f && l->drawingAt(l->sourceFrame(f - 1)) == d && previous == image) {
                auto run = frames.last().toObject();
                run["duration"] = run["duration"].toInt() + 1;
                frames[frames.size() - 1] = run;
                continue;
            }
            previous = image;
            auto key = id + "." + QString("%1").arg(f + 1, 4, 10, QChar('0'));
            QString file;
            if (d) {
                file = "frames/" + key + ".png";
                if (!image.save(tmp.filePath(file)))
                    return QObject::tr("Cannot write %1.").arg(file);
            }
            frames.append(QJsonObject { { "id", key },
                { "name", d ? key : QStringLiteral("_blank") }, { "fileName", file },
                { "frameNumber", f }, { "duration", 1 }, { "position", center }, { "opacity", 1.0 },
                { "width", image.width() }, { "height", image.height() } });
        }
        stack.append(QJsonObject { { "id", id }, { "name", l->name }, { "type", "paintlayer" },
            { "fileType", "png" }, { "frames", frames }, { "animated", frames.size() > 1 },
            { "childLayers", QJsonArray { } }, { "position", center }, { "width", s.width },
            { "height", s.height }, { "opacity", 1.0 }, { "visible", l->isEffectivelyVisible() },
            { "reference", l->reference }, { "blendingMode", mode(l->blend) },
            { "passThrough", false }, { "inheritAlpha", false }, { "label", -1 } });
    }
    root["layers"] = stack;
    const auto json = QJsonDocument(root).toJson();
    QFile file(tmp.filePath(dest.completeBaseName() + ".oca"));
    if (!file.open(QIODevice::WriteOnly) || file.write(json) != json.size() || !file.flush())
        return file.errorString();
    file.close();
    if (progress && !progress(total, total))
        return QObject::tr("Cancelled");
    if (!QDir().rename(tmp.path(), dest.absoluteFilePath()))
        return QObject::tr("Cannot publish OCA package. Check the destination.");
    tmp.setAutoRemove(false);
    return { };
}
namespace {
    void saveOca(const AppContext &ctx)
    {
        if (!ctx.doc || !specGateAllows(ctx.doc, ctx.window))
            return;
        auto title = QObject::tr("Export OCA — New Package Folder");
        QFileDialog dialog(ctx.window, title, QStringLiteral("Animation.oca"),
            QObject::tr("Open Cel Animation (*.oca)"));
        dialog.setDefaultSuffix("oca");
        dialog.setAcceptMode(QFileDialog::AcceptSave);
        dialog.setOption(QFileDialog::DontConfirmOverwrite);
        if (!dialog.exec())
            return;
        auto snap = fillops::snapshotScene(ctx.doc->scene());
        QProgressDialog bar(QObject::tr("Writing camera-sized PNG layers…"), QObject::tr("Cancel"),
            0, 1, ctx.window);
        bar.setWindowModality(Qt::WindowModal);
        bar.setMinimumDuration(0);
        bar.setAutoReset(false);
        auto error = io::exportOca(*snap, dialog.selectedFiles().first(), [&](int n, int total) {
            bar.setMaximum(total);
            bar.setValue(n);
            return !bar.wasCanceled();
        });
        if (!error.isEmpty() && !bar.wasCanceled())
            QMessageBox::warning(ctx.window, title, error);
    }
}
WP_REGISTER_COMMAND(
    { "file.exportOca", QT_TRANSLATE_NOOP("wp::Commands", "Export Open Cel Animation (.oca)..."),
        "File", 543, { }, saveOca, { }, { }, "actions/export" })
}
