#pragma once

// Shared by the two tests of repainting in part: drawing on a layer that has
// effects, a mask, a blend mode or clipping redraws only around the pen, and
// what the canvas then shows must be what a plain render of everything shows.
// Two programs, so that neither runs long.

#include "PerfSupport.h"

#include "canvas/CanvasView.h"
#include "comic/Tone.h"
#include "core/Document.h"
#include "render/EffectSpill.h"
#include "tools/ToolManager.h"
#include "tools/drawing/PencilTool.h"

#include <QApplication>
#include <QPainter>
#include <QPointingDevice>
#include <QTabletEvent>
#include <QTest>
#include <QUndoStack>

#include <cmath>

using namespace wp;

namespace {

const QPointingDevice &stylus()
{
    static const QPointingDevice device(QStringLiteral("test pen"), 1, QInputDevice::DeviceType::Stylus,
        QPointingDevice::PointerType::Pen,
        QInputDevice::Capability::Position | QInputDevice::Capability::Pressure, 1, 2);
    return device;
}

void pen(QWidget *w, QEvent::Type type, const QPointF &at, double pressure, quint64 ms)
{
    const bool up = type == QEvent::TabletRelease;
    QTabletEvent e(type, &stylus(), at, w->mapToGlobal(at), pressure, 0, 0, 0, 0, 0, Qt::NoModifier,
        type == QEvent::TabletMove ? Qt::NoButton : Qt::LeftButton, up ? Qt::NoButton : Qt::LeftButton);
    e.setTimestamp(ms);
    QApplication::sendEvent(w, &e);
}

void show()
{
    QApplication::sendPostedEvents(nullptr, QEvent::UpdateRequest);
}

// Three painted layers (bitmap), the middle one to draw on.
QVector<Uid> setUp(Document &doc, int width, int height)
{
    doc.setSceneSettings(width, height, 24, 1, Qt::white);
    QVector<Uid> ids { doc.currentLayerUid() };
    while (ids.size() < 3)
        ids << doc.addLayer(LayerType::Drawing)->uid;
    for (int i = 0; i < ids.size(); ++i) {
        const QString name = doc.createDrawing(ids[i], 0);
        Layer *l = doc.scene().findLayer(ids[i]);
        l->artMode.fill(ArtMode::Bitmap);
        BitmapCanvas &b = l->drawings.at(name).layer(ArtLayer::Line).bitmap;
        b.ensureCovers(QRectF(-width / 2.0, -height / 2.0, width, height));
        QPainter p(&b.edit());
        p.setRenderHint(QPainter::Antialiasing);
        // Around the middle, where the pen goes: big shapes, thin lines, dots.
        const QPointF o = b.toPixel(QPointF(-200 + 120 * i, -120 + 70 * i));
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(60 * i, 120, 220 - 80 * i, 150));
        p.drawRect(QRectF(o, QSizeF(220, 140)));
        p.setBrush(QColor(250, 230 - 90 * i, 60));
        for (int k = 0; k < 24; ++k)
            p.drawEllipse(o + QPointF((k * 67 + i * 13) % 330 - 40, (k * 41) % 240 - 30), 2 + k % 7, 2 + k % 5);
        p.setPen(QPen(QColor(20, 30, 40), 1.5 + i));
        for (int k = 0; k < 9; ++k)
            p.drawLine(o + QPointF(k * 37 - 30, -40), o + QPointF(300 - k * 29, 190));
    }
    doc.setCurrentArtLayer(ArtLayer::Line);
    doc.setCurrentLayer(ids[1]);
    doc.notifyLayersChanged();
    return ids;
}

// The effect with its lengths turned up, so that a margin too small would show.
LayerEffect strong(LayerEffect::Type type)
{
    LayerEffect e = LayerEffect::create(type);
    for (const ParamSpec &spec : LayerEffect::paramSpecs(type)) {
        if (spec.kind != ParamSpec::Kind::Number)
            continue;
        for (const char *length : { "radius", "width", "size", "distance", "offsetX", "offsetY", "amount",
                 "softness" })
            if (spec.key == QLatin1String(length) && spec.max > 3)
                e.params[spec.key] = std::min(spec.max, 30.0);
    }
    return e;
}

QPointF along(const QWidget &w, int i)
{
    return { w.width() * (0.35 + 0.006 * i), w.height() * (0.5 + 0.1 * std::sin(i * 0.35)) };
}

} // namespace

namespace {

// Draws a stroke and checks the canvas after every few samples. Returns the
// most pixels one sample rendered, as a share of the view.
inline double stroke(
    Document &doc, int *mismatches, double *msPerSample = nullptr, bool verify = true, int samples = 30)
{
    CanvasView canvas(&doc);
    ToolManager tools(&doc, &canvas);
    canvas.setToolManager(&tools);
    canvas.resize(480, 360);
    canvas.show();
    if (!QTest::qWaitForWindowExposed(&canvas))
        return -1;
    tools.setCurrentTool(QStringLiteral("pencil"));
    qobject_cast<PencilTool *>(tools.currentTool())->settings() = PencilTool::Settings();
    canvas.setZoom(1.0);
    canvas.invalidate(); // As when the view has come to rest
    canvas.repaint();
    const int before = CanvasView::cacheMismatches();
    quint64 ms = 1000;
    pen(&canvas, QEvent::TabletPress, along(canvas, 0), 0.8, ms);
    show();
    qint64 most = 0;
    QVector<double> times;
    for (int i = 1; i <= samples; ++i) {
        // Comparing costs a whole render: a few times in the stroke.
        CanvasView::setCacheVerification(verify && i == samples / 2);
        QElapsedTimer t;
        t.start();
        pen(&canvas, QEvent::TabletMove, along(canvas, i), 0.8, ms += 4);
        show();
        times << t.nsecsElapsed() / 1e6;
        most = std::max(most, canvas.lastRenderedPixels());
    }
    CanvasView::setCacheVerification(verify);
    pen(&canvas, QEvent::TabletRelease, along(canvas, samples), 0.0, ms += 4);
    show();
    CanvasView::setCacheVerification(false);
    if (mismatches)
        *mismatches = CanvasView::cacheMismatches() - before;
    if (msPerSample) {
        std::sort(times.begin(), times.end());
        *msPerSample = times[times.size() / 2];
    }
    const double dpr = canvas.devicePixelRatioF();
    doc.undoStack()->setClean();
    return double(most) / (480 * dpr * 360 * dpr);
}

} // namespace
