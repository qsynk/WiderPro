#include "SvgExport.h"

#include "app/CommandRegistry.h"
#include "core/Document.h"
#include "io/spec/SpecCheckDialog.h"
#include "render/Renderer.h"
#include "tools/inkpaint/FillOps.h"

#include <QBuffer>
#include <QFileDialog>
#include <QMainWindow>
#include <QMessageBox>
#include <QProgressDialog>
#include <QSaveFile>
#include <QSvgGenerator>

namespace wp {
QString io::exportSvg(
    const Scene &s, int frame, const QString &path, const std::function<bool(int, int)> &progress)
{
    if (frame < 0 || frame >= s.frameCount || s.width <= 0 || s.height <= 0)
        return QObject::tr("Invalid frame or camera size.");
    QBuffer data;
    data.open(QIODevice::WriteOnly);
    QSvgGenerator svg;
    svg.setOutputDevice(&data);
    svg.setSize({ s.width, s.height });
    svg.setResolution(96);
    svg.setViewBox(QRect(0, 0, s.width, s.height));
    QPainter painter;
    if (!painter.begin(&svg))
        return QObject::tr("Cannot initialize SVG writer.");
    auto layers = s.outputDrawingLayers();
    for (int i = layers.size(); i > 0; --i) {
        if (progress && !progress(layers.size() - i, layers.size()))
            return QObject::tr("Cancelled");
        auto *l = layers[i - 1];
        bool omit = !l->isEffectivelyVisible();
        for (auto *p = l; p; p = p->parent)
            omit |= p->draft || p->selectionStore
                || (p->correction && !Scene::includeCorrectionsInOutput());
        const int source = l->sourceFrame(frame);
        auto *d = l->drawingAt(source);
        if (omit || !d || l->worldOpacity(frame) <= 0)
            continue;
        DrawingStyle style;
        style.skipBitmap = true;
        style.frame = source;
        style.opacity = l->worldOpacity(frame);
        painter.setTransform(l->worldTransform(frame) * s.cameraToOutput(frame));
        Renderer::drawCel(painter, *l, *d, s.palettes, style, true);
    }
    if (!painter.end())
        return QObject::tr("Cannot finish SVG.");
    const auto &bytes = data.data();
    if (!bytes.contains("<path") && !bytes.contains("<poly") && !bytes.contains("<line"))
        return QObject::tr("No visible vector artwork on this frame.");
    if (progress && !progress(layers.size(), layers.size()))
        return QObject::tr("Cancelled");
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit())
        return file.errorString();
    return { };
}
namespace {
    void saveSvg(const AppContext &ctx)
    {
        if (!ctx.doc || !specGateAllows(ctx.doc, ctx.window))
            return;
        auto title = QObject::tr("Export Current Frame — Visible Vectors Only");
        QFileDialog dialog(ctx.window, title, { }, QObject::tr("SVG artwork (*.svg)"));
        dialog.setAcceptMode(QFileDialog::AcceptSave);
        dialog.setDefaultSuffix("svg");
        if (!dialog.exec())
            return;
        auto scene = fillops::snapshotScene(ctx.doc->scene());
        QProgressDialog bar(
            QObject::tr("Writing paths without bitmaps, masks, blending or effects…"),
            QObject::tr("Cancel"), 0, 1, ctx.window);
        bar.setWindowModality(Qt::WindowModal);
        bar.setAutoClose(false);
        bar.setAutoReset(false);
        auto error = io::exportSvg(
            *scene, ctx.doc->currentFrame(), dialog.selectedFiles().first(), [&](int n, int total) {
                bar.setMaximum(total);
                bar.setValue(n);
                return !bar.wasCanceled();
            });
        if (!error.isEmpty() && !bar.wasCanceled())
            QMessageBox::warning(ctx.window, title, error);
    }
}
WP_REGISTER_COMMAND(
    { "file.exportSvg", QT_TRANSLATE_NOOP("wp::Commands", "Export Frame as SVG (Vectors Only)..."),
        "File", 541, { }, saveSvg, { }, { }, "actions/export" })
}
