// Brush presets, response curves, the brush library, the raster stroke and
// vector stroke contracts (src/core/BrushPreset.h, BrushLibrary.h,
// render/brush/*, geom/BrushVectorStroke.h).

#include "core/BrushLibrary.h"
#include "geom/BrushVectorStroke.h"
#include "render/brush/BrushPreview.h"
#include "render/brush/RasterBrushStroke.h"
#include "widgets/ResponseCurveEditor.h"

#include <QJsonDocument>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>

#include <cmath>

using namespace wp;

namespace {

int paintedPixels(const QImage &img)
{
    int n = 0;
    const QImage argb = img.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    for (int y = 0; y < argb.height(); ++y) {
        const auto *row = reinterpret_cast<const QRgb *>(argb.constScanLine(y));
        for (int x = 0; x < argb.width(); ++x)
            n += qAlpha(row[x]) > 0;
    }
    return n;
}

} // namespace

class TestBrushes : public QObject {
    Q_OBJECT

private slots:
    void initTestCase()
    {
        // Keep the library's settings and brush folder out of the user's own.
        QStandardPaths::setTestModeEnabled(true);
    }

    void responseCurveIsMonotoneAndClamped()
    {
        const ResponseCurve linear;
        QVERIFY(linear.isLinear());
        for (double x : { 0.0, 0.25, 0.5, 1.0 })
            QCOMPARE(linear.map(x), x);
        QCOMPARE(linear.map(-1), 0.0);
        QCOMPARE(linear.map(2), 1.0);
        QCOMPARE(linear.map(std::nan("")), 0.0);

        // Steep then flat: a naive cubic would overshoot past 1 and dip.
        const ResponseCurve steep({ { 0, 0 }, { 0.1, 0.9 }, { 0.2, 1.0 }, { 1, 1 } });
        double previous = -1;
        for (int i = 0; i <= 1000; ++i) {
            const double y = steep.map(i / 1000.0);
            QVERIFY2(y >= previous - 1e-12, "curve must never go down");
            QVERIFY(y >= 0.0 && y <= 1.0);
            previous = y;
        }
        QCOMPARE(steep.map(0.1), 0.9);

        // Unsorted input, duplicates and out-of-range points.
        const ResponseCurve messy({ { 1.4, 1.2 }, { 0.5, 0.2 }, { 0.5, 0.3 }, { -1, 0 } });
        QCOMPARE(messy.points().size(), 3);
        QCOMPARE(messy.points().first(), QPointF(0, 0));
        QCOMPARE(messy.map(0.5), 0.3);
        QCOMPARE(ResponseCurve({ { 0.3, 0.3 } }).points().size(), 2); // Falls back to linear

        const ResponseCurve soft = ResponseCurve::power(0.5);
        QVERIFY(soft.map(0.25) > 0.4); // Light touches count more
        QCOMPARE(ResponseCurve::fromJson(steep.toJson()), steep);
    }

    void curveEditorEditsPoints()
    {
        ResponseCurveEditor editor;
        editor.resize(220, 180);
        editor.show();
        QSignalSpy changed(&editor, &ResponseCurveEditor::curveChanged);
        QSignalSpy finished(&editor, &ResponseCurveEditor::editingFinished);
        // Click in empty space at the middle adds a point; drag it up.
        const QPoint mid(110, 140);
        QTest::mousePress(&editor, Qt::LeftButton, {}, mid);
        QTest::mouseMove(&editor, QPoint(110, 50));
        QTest::mouseRelease(&editor, Qt::LeftButton, {}, QPoint(110, 50));
        QVERIFY(changed.count() >= 1);
        QCOMPARE(finished.count(), 1);
        QCOMPARE(editor.curve().points().size(), 3);
        QVERIFY(editor.curve().map(0.5) > 0.6); // Raised
        // Double-click removes it again; end points stay.
        const QPointF handle = editor.curve().points().at(1);
        const QPoint at(int(10 + handle.x() * 200), int(170 - handle.y() * 160));
        QTest::mouseDClick(&editor, Qt::LeftButton, {}, at);
        QCOMPARE(editor.curve().points().size(), 2);
        QTest::mouseDClick(&editor, Qt::LeftButton, {}, QPoint(10, 170));
        QCOMPARE(editor.curve().points().size(), 2);
    }

    void tiltBecomesAltitudeAndDirection()
    {
        QCOMPARE(PenState::altitudeFromTilt(0, 0), 1.0);
        QVERIFY(std::abs(PenState::altitudeFromTilt(45, 0) - 0.5) < 1e-6);
        QVERIFY(PenState::altitudeFromTilt(60, 60) < PenState::altitudeFromTilt(30, 0));
        const double right = PenState::directionFromTilt(30, 0);
        const double up = PenState::directionFromTilt(0, -30);
        QVERIFY(std::abs(right - 0.0) < 1e-6 || std::abs(right - 1.0) < 1e-6);
        QVERIFY(std::abs(up - 0.25) < 1e-6);
    }

    void dynamicsAndDabs()
    {
        BrushPreset p = BrushPreset::defaultPen();
        p.size = 10;
        PenState pen;
        pen.pressure = 0.0;
        QVERIFY(std::abs(evaluateDab(p, pen, {}, 1000).size - 1.5) < 1e-9); // minimum 0.15
        pen.pressure = 1.0;
        QCOMPARE(evaluateDab(p, pen, {}, 1000).size, 10.0);
        // Start taper: thin at the start, full after taperStart.
        p.taperStart = 50;
        QVERIFY(evaluateDab(p, pen, {}, 0).size < 1.0);
        QCOMPARE(evaluateDab(p, pen, {}, 60).size, 10.0);
        // A descending curve: texture strength falls as pressure rises.
        BrushDynamic d;
        d.input = PenInput::Pressure;
        d.curve = ResponseCurve({ { 0, 1 }, { 1, 0 } });
        d.minimum = 0.4;
        pen.pressure = 1.0;
        QCOMPARE(d.factor(pen), 0.4);
        pen.pressure = 0.0;
        QCOMPARE(d.factor(pen), 1.0);
        QCOMPARE(BrushDynamic().factor(pen), 1.0); // No input: no effect
    }

    void presetRoundTripsThroughJson()
    {
        BrushPreset p = builtinBrushPresets().at(2); // Real pencil: texture + dynamics
        QVERIFY(!p.texture.isNull());
        p.tip.shape = BrushTip::Shape::Image;
        p.tip.image = QImage(16, 8, QImage::Format_Grayscale8);
        p.tip.image.fill(200);
        p.hueJitter = 0.2;
        p.blend = BrushBlend::Smudge;
        const QByteArray bytes = QJsonDocument(p.toJson()).toJson();
        QString error;
        const auto back = BrushPreset::fromJson(QJsonDocument::fromJson(bytes).object(), &error);
        QVERIFY2(back, qPrintable(error));
        QCOMPARE(back->id, p.id);
        QCOMPARE(back->name, p.name);
        QCOMPARE(back->size, p.size);
        QVERIFY(back->sizeDynamic == p.sizeDynamic);
        QVERIFY(back->flowDynamic == p.flowDynamic);
        QVERIFY(back->texture.strengthDynamic == p.texture.strengthDynamic);
        QCOMPARE(back->texture.image.size(), p.texture.image.size());
        QCOMPARE(back->tip.image.size(), QSize(16, 8));
        QCOMPARE(back->blend, BrushBlend::Smudge);
        QCOMPARE(back->hueJitter, 0.2);
        QVERIFY(!back->builtin); // Files never carry built-in status
    }

    void badPresetFilesAreRejectedOrClamped()
    {
        QString error;
        QVERIFY(!BrushPreset::fromJson(QJsonObject { { "format", "other" } }, &error));
        QVERIFY(!error.isEmpty());
        QVERIFY(!BrushPreset::fromJson(
            QJsonObject { { "format", "widerpro-brush" }, { "version", 99 } }, &error));
        QJsonObject o = BrushPreset::defaultPen().toJson();
        o["size"] = 1e12;
        o["spacing"] = -5;
        o["opacity"] = 7;
        QJsonObject tip = o["tip"].toObject();
        tip["shape"] = "image";
        tip["image"] = "not base64 png";
        o["tip"] = tip;
        const auto p = BrushPreset::fromJson(o, &error);
        QVERIFY(p);
        QVERIFY(p->size <= 5000);
        QVERIFY(p->spacing >= 0.01);
        QCOMPARE(p->opacity, 1.0);
        QCOMPARE(p->tip.shape, BrushTip::Shape::Round); // Unreadable tip falls back
    }

    void libraryManagesUserAndBuiltinPresets()
    {
        QTemporaryDir dir;
        BrushLibrary *lib = BrushLibrary::instance();
        lib->setUserFolder(dir.path());
        QVERIFY(lib->groups().size() >= 5);
        const auto pens = lib->presets(QString::fromLatin1(brushgroup::Pen));
        QVERIFY(!pens.isEmpty());
        const QString gpen = pens.first()->id;
        QVERIFY(lib->preset(gpen)->builtin);

        // Change a built-in: stored as an override, then reset.
        BrushPreset changed = *lib->preset(gpen);
        changed.size = 33;
        QVERIFY(lib->updatePreset(changed));
        QCOMPARE(lib->preset(gpen)->size, 33.0);
        QVERIFY(lib->preset(gpen)->builtin);
        QVERIFY(lib->isModifiedBuiltin(gpen));
        lib->setUserFolder(dir.path()); // Reload from disk
        QCOMPARE(lib->preset(gpen)->size, 33.0);
        QVERIFY(lib->resetPreset(gpen));
        QCOMPARE(lib->preset(gpen)->size, lib->builtinPreset(gpen)->size);
        QVERIFY(!lib->isModifiedBuiltin(gpen));
        QVERIFY(!lib->removePreset(gpen)); // Built-ins stay

        // User presets: add, reorder, export/import, remove.
        const QString mine = lib->addPreset(lib->preset(gpen)->duplicate(QStringLiteral("Mine")));
        QVERIFY(!lib->preset(mine)->builtin);
        QVERIFY(lib->movePreset(mine, 0));
        QCOMPARE(lib->presets(QString::fromLatin1(brushgroup::Pen)).first()->id, mine);
        const QString file = dir.filePath(QStringLiteral("export.wpbrush"));
        QVERIFY(lib->exportPreset(mine, file));
        const QStringList imported = lib->importFile(file);
        QCOMPARE(imported.size(), 1);
        QVERIFY(imported.first() != mine); // The same file twice: a copy
        lib->setUserFolder(dir.path());
        QVERIFY(lib->preset(mine));
        QVERIFY(lib->removePreset(mine));
        QVERIFY(!lib->preset(mine));

        // An image becomes a brush tip.
        QImage star(32, 32, QImage::Format_ARGB32);
        star.fill(Qt::transparent);
        star.setPixelColor(16, 16, Qt::black);
        const QString png = dir.filePath(QStringLiteral("tip.png"));
        QVERIFY(star.save(png));
        const QStringList tip = lib->importFile(png);
        QCOMPARE(tip.size(), 1);
        QCOMPARE(lib->preset(tip.first())->tip.shape, BrushTip::Shape::Image);
        QString error;
        QVERIFY(lib->importFile(dir.filePath(QStringLiteral("nothing.xyz")), &error).isEmpty());
        QVERIFY(!error.isEmpty());

        // Current preset per tool, with a fallback.
        lib->setCurrentPresetId(QStringLiteral("brush"), QString());
        QCOMPARE(lib->currentPresetId(QStringLiteral("brush"), QString::fromLatin1(brushgroup::Pen)),
            lib->presets(QString::fromLatin1(brushgroup::Pen)).first()->id);
        lib->setCurrentPresetId(QStringLiteral("brush"), gpen);
        QCOMPARE(lib->currentPresetId(QStringLiteral("brush"), {}), gpen);
    }

    void rasterStrokePaintsAndErases()
    {
        BitmapCanvas canvas;
        canvas.setImage(QImage(200, 100, QImage::Format_ARGB32_Premultiplied));
        canvas.edit().fill(Qt::transparent);
        BrushPreset pen = BrushPreset::defaultPen();
        pen.size = 10;
        RasterBrushStroke stroke(pen, Qt::black, 1.0);
        stroke.setRandomSeed(1);
        PenSample s;
        s.pos = QPointF(20, 50);
        stroke.begin(canvas, s);
        QVERIFY(stroke.isActive());
        s.pos = QPointF(180, 50);
        stroke.add(s);
        stroke.end();
        QVERIFY(!stroke.isActive());
        const QRectF changed = stroke.takeChangedRect();
        QVERIFY(changed.contains(QPointF(100, 50)));
        QVERIFY(stroke.takeChangedRect().isEmpty());
        const int painted = paintedPixels(canvas.image());
        QVERIFY(painted > 1000);

        BrushPreset eraser = pen;
        eraser.blend = BrushBlend::Erase;
        eraser.size = 30;
        RasterBrushStroke erase(eraser, Qt::black, 1.0);
        s.pos = QPointF(90, 50);
        erase.begin(canvas, s);
        s.pos = QPointF(110, 50);
        erase.add(s);
        erase.end();
        QVERIFY(paintedPixels(canvas.image()) < painted);
    }

    void everyBuiltinBrushHasAPreview()
    {
        for (const BrushPreset &p : builtinBrushPresets()) {
            const QImage img = renderBrushPreview(p, QSize(160, 40), Qt::black, 2.0);
            QCOMPARE(img.size(), QSize(320, 80));
            QCOMPARE(img.devicePixelRatio(), 2.0);
            QVERIFY2(paintedPixels(img) > 50, qPrintable(p.name));
        }
    }

    void vectorStrokeWidthsFollowPressure()
    {
        BrushPreset p = BrushPreset::defaultPen();
        p.size = 12;
        QVector<PenSample> samples;
        for (int i = 0; i <= 10; ++i) {
            PenSample s;
            s.pos = QPointF(i * 10, 0);
            s.pressure = i / 10.0;
            samples.push_back(s);
        }
        const VectorStroke s = geom::buildBrushVectorStroke(p, samples, 7, 0.5);
        QCOMPARE(s.type, StrokeType::Brush);
        QCOMPARE(s.color, ColorId(7));
        QCOMPARE(s.width, 6.0f); // 12 stage px at 0.5 units per pixel
        QCOMPARE(s.points.size(), 11);
        QVERIFY(s.points.first().pressure < s.points.last().pressure);
        QVERIFY(std::abs(s.points.first().pressure - 0.15) < 1e-6);
    }
};

QTEST_MAIN(TestBrushes)
#include "tst_brushes.moc"
