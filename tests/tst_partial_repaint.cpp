// Drawing on a layer that has effects, a mask, a blend mode or clipping redraws
// only around the pen. What the canvas then shows must be what a plain render
// of everything shows.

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
        QPainter p(&b.image);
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

class TestPartialRepaint : public QObject {
    Q_OBJECT

    // Draws a stroke and checks the canvas after every few samples. Returns the
    // most pixels one sample rendered, as a share of the view.
    double stroke(Document &doc, int *mismatches, double *msPerSample = nullptr, bool verify = true)
    {
        CanvasView canvas(&doc);
        ToolManager tools(&doc, &canvas);
        canvas.setToolManager(&tools);
        canvas.resize(640, 480);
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
        for (int i = 1; i <= 40; ++i) {
            // Comparing costs a whole render: a few times in the stroke.
            CanvasView::setCacheVerification(verify && i == 20);
            QElapsedTimer t;
            t.start();
            pen(&canvas, QEvent::TabletMove, along(canvas, i), 0.8, ms += 4);
            show();
            times << t.nsecsElapsed() / 1e6;
            most = std::max(most, canvas.lastRenderedPixels());
        }
        CanvasView::setCacheVerification(verify);
        pen(&canvas, QEvent::TabletRelease, along(canvas, 40), 0.0, ms += 4);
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
        return double(most) / (640 * dpr * 480 * dpr);
    }

private slots:
    void everyEffectLooksTheSame_data()
    {
        QTest::addColumn<int>("type");
        QTest::addColumn<bool>("turnedUp");
        for (LayerEffect::Type type : LayerEffect::allTypes())
            for (bool turnedUp : { false, true })
                QTest::addRow("%s%s", qPrintable(LayerEffect::typeName(type)), turnedUp ? ", turned up" : "")
                    << int(type) << turnedUp;
    }
    void everyEffectLooksTheSame()
    {
        QFETCH(int, type);
        QFETCH(bool, turnedUp);
        const auto t = LayerEffect::Type(type);
        const LayerEffect effect = turnedUp ? strong(t) : LayerEffect::create(t);
        Document doc;
        const QVector<Uid> ids = setUp(doc, 960, 720);
        doc.scene().findLayer(ids[1])->effects.push_back(effect);
        doc.notifyLayersChanged();
        int wrong = 0;
        const double share = stroke(doc, &wrong);
        QCOMPARE(wrong, 0);
        // A small effect that stays near its art costs only around the pen.
        const auto spill = effectSpill(effect, 1.0);
        if (spill && *spill < 40)
            QVERIFY2(share < 0.4, qPrintable(QString::number(share)));
    }

    void mixedLayersLookTheSame_data()
    {
        QTest::addColumn<int>("what");
        const char *names[] = { "blend mode above", "current multiplies", "clipped", "clip base",
            "mask", "monochrome", "group blur", "adjustment above", "blur on another" };
        for (int i = 0; i < 9; ++i)
            QTest::addRow("%s", names[i]) << i;
    }
    void mixedLayersLookTheSame()
    {
        QFETCH(int, what);
        Document doc;
        const QVector<Uid> ids = setUp(doc, 960, 720);
        Layer *current = doc.scene().findLayer(ids[1]);
        // The front-most of the three.
        Layer *above = doc.scene().layersInOrder().first();
        if (above == current)
            above = doc.scene().layersInOrder().last();
        LayerEffect blur = LayerEffect::create(LayerEffect::Type::Blur);
        blur.params[QStringLiteral("radius")] = 9;
        switch (what) {
        case 0:
            above->blend = BlendMode::Multiply;
            break;
        case 1:
            current->blend = BlendMode::Multiply;
            break;
        case 2:
            current->clipToBelow = true;
            break;
        case 3:
            above->clipToBelow = true;
            break;
        case 4: {
            current->mask.emplace();
            BitmapCanvas &b = current->mask->art.bitmap;
            b.ensureCovers(QRectF(-100, -100, 200, 200));
            QPainter p(&b.image);
            p.fillRect(QRectF(b.toPixel(QPointF(-40, -90)), QSizeF(80, 180)), Qt::black);
            break;
        }
        case 5:
            current->monochrome = true;
            break;
        case 6: {
            Layer *group = doc.addLayer(LayerType::Group);
            group->effects.push_back(blur);
            const Uid groupUid = group->uid;
            doc.moveLayer(ids[1], groupUid, 0);
            doc.setCurrentLayer(ids[1]);
            break;
        }
        case 7: {
            Layer *adjust = doc.addLayer(LayerType::Adjustment);
            adjust->effects.push_back(blur);
            const Uid adjustUid = adjust->uid;
            doc.moveLayer(adjustUid, doc.scene().root->uid, 0);
            doc.setCurrentLayer(ids[1]);
            break;
        }
        case 8:
            above->effects.push_back(blur);
            above->blend = BlendMode::Screen;
            break;
        }
        doc.notifyLayersChanged();
        int wrong = 0;
        const double share = stroke(doc, &wrong);
        QCOMPARE(wrong, 0);
        QVERIFY2(share < 0.4, qPrintable(QString::number(share)));
    }

    void tonesLookTheSame()
    {
        // The pattern is worked out for each pixel from its place on the page.
        for (const int toned : { 0, 1, 2 }) {
            Document doc;
            const QVector<Uid> ids = setUp(doc, 900, 700);
            for (int i = 0; i < ids.size(); ++i)
                if (i == toned || toned == 2)
                    comic::setTone(doc, ids[i], comic::Tone());
            doc.setCurrentLayer(ids[1]);
            int mismatches = 0;
            const double share = stroke(doc, &mismatches);
            QVERIFY(share >= 0);
            QCOMPARE(mismatches, 0);
            QVERIFY2(share < 0.3, qPrintable(QString::number(share)));
        }
    }

    void aSampleCostsAroundThePen()
    {
        double times[2] = {};
        for (int effect = 0; effect < 2; ++effect) {
            Document doc;
            const QVector<Uid> ids = setUp(doc, 3840, 2160);
            if (effect)
                doc.scene().findLayer(ids[1])->effects.push_back(
                    LayerEffect::create(LayerEffect::Type::Glow));
            doc.notifyLayersChanged();
            const double share = stroke(doc, nullptr, &times[effect], false);
            QVERIFY(share >= 0 && share < 0.4);
        }
        qInfo("sample on a 4K layer: plain %.2f ms, with a glow %.2f ms", times[0], times[1]);
        QVERIFY2(times[1] < wptest::perfLimitMs(8), "drawing on a layer with an effect lags");
    }
};

QTEST_MAIN(TestPartialRepaint)
#include "tst_partial_repaint.moc"
