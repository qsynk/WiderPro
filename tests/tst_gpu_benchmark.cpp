#include "canvas/CanvasView.h"
#include "core/Document.h"
#include "io/export/ExportWriters.h"
#include "io/export/VideoEncoding.h"
#include "render/brush/RasterBrushStroke.h"
#include "render/filters/BitmapFilters.h"
#include "render/gpu/Presentation.h"

#include <QCryptographicHash>
#include <QElapsedTimer>
#include <QPainter>
#include <QTemporaryDir>
#include <QTest>

#include <cmath>
#ifdef Q_OS_UNIX
#include <sys/resource.h>
#endif
using namespace wp;
namespace {
double ms(const QElapsedTimer &timer)
{
    return timer.nsecsElapsed() / 1e6;
}
QByteArray hash(const QImage &img)
{
    return QCryptographicHash::hash(
        QByteArrayView(reinterpret_cast<const char *>(img.constBits()), img.sizeInBytes()),
        QCryptographicHash::Sha256)
        .toHex();
}
void fill(Document &doc, int layers)
{
    doc.setSceneSettings(1920, 1080, 24, 48, Qt::white);
    for (int i = 0; i < layers; ++i) {
        auto *l = doc.addLayer(LayerType::Drawing);
        doc.setCurrentLayer(l->uid);
        auto *drawing = doc.editableDrawing();
        VectorStroke s;
        s.uid = newUid();
        s.color = doc.currentColor();
        s.width = s.minWidth = 3;
        for (int j = 0; j < 80; ++j) {
            StrokePoint p;
            p.pos
                = { double(j * 24 - 950), double(i % 100 * 10 - 500) + 9 * std::sin(.45 * j + i) };
            s.points.append(p);
        }
        drawing->layer(ArtLayer::Line).strokes.push_back(s);
        doc.exposeDrawing(l->uid, 0, 39, drawing->name);
    }
}
}
class TestGpuBenchmark : public QObject {
    Q_OBJECT
    bool full = qEnvironmentVariableIntValue("WP_GPU_BENCHMARK");
private slots:
    void renderAndScrub()
    {
        Document doc;
        fill(doc, full ? 300 : 3);
        QElapsedTimer t;
        for (double scale : { 1., 2., 4. }) {
            if (!full && scale != 1)
                continue;
            t.start();
            auto img = Renderer::renderFrame(doc.scene(), 0, scale, false);
            const auto cost = ms(t);
            QVERIFY(!img.isNull());
            qInfo() << img.size() << "render ms, bytes" << cost << img.sizeInBytes() << hash(img);
        }
        CanvasView canvas(&doc);
        canvas.resize(full ? 1920 : 320, full ? 1080 : 180);
        canvas.setZoom(full ? 1. : .16);
        QImage target(canvas.size(), QImage::Format_ARGB32_Premultiplied);
        canvas.render(&target);
        const auto first = hash(target);
        const int n = full ? 24 : 3;
        for (int pass = 0; pass < 2; ++pass) {
            t.start();
            for (int f = 1; f <= n; ++f) {
                doc.setCurrentFrame(pass == 0 ? f : n + 1 - f);
                canvas.render(&target);
            }
            const auto elapsed = ms(t);
            QCOMPARE(hash(target), first);
            qInfo() << "hold reuse" << !qEnvironmentVariableIntValue("WIDERPRO_NO_HOLD_REUSE")
                    << "pass, frames, total ms, mean ms" << pass << n << elapsed << elapsed / n;
        }
        doc.setCurrentFrame(42);
        canvas.render(&target);
        QVERIFY(hash(target) != first);
        doc.setCurrentFrame(1);
        canvas.render(&target);
        QCOMPARE(hash(target), first);
        if (!full)
            return;
        BitmapCanvas bitmap;
        BrushPreset preset;
        preset.size = 24;
        RasterBrushStroke stroke(preset, Qt::black, 1);
        stroke.setRandomSeed(42);
        stroke.begin(bitmap, { { 10, 100 }, .2 });
        t.start();
        for (int i = 1; i <= 500; ++i)
            stroke.add({ { 10. + i * 3, 100. + 30. * std::sin(.05 * i) }, (i % 100 + 1) * .01 });
        stroke.end();
        qInfo() << "500 pressure samples, raster work ms" << ms(t);
        QVERIFY(!bitmap.image.isNull());
    }
    void planes()
    {
        if (!full || !qEnvironmentVariableIsSet("WP_TEST_RHI"))
            return;
        gpu::Options opts;
        opts.api = qEnvironmentVariable("WP_TEST_RHI");
        opts.textureMiB = 384;
        std::unique_ptr<gpu::Presentation> host(
            gpu::Presentation::create(nullptr, gpu::detect(), opts, true));
        QVERIFY(host);
        host->show();
        QVERIFY(QTest::qWaitForWindowExposed(host.get()));
        for (QSize size : { QSize(1920, 1080), QSize(3840, 2160), QSize(7680, 4320) }) {
            if (size.width() > 3840 && !qEnvironmentVariableIntValue("WP_GPU_BENCH_8K"))
                continue;
            host->resize(size);
            QTest::qWait(40);
            QImage back(size, QImage::Format_ARGB32_Premultiplied);
            QImage ink(size, back.format());
            QVERIFY(!back.isNull() && !ink.isNull());
            back.fill(QColor(50, 80, 120));
            ink.fill(QColor(255, 10, 180, 91));
            QElapsedTimer t;
            t.start();
            QVERIFY(host->present({ back, ink }, { }, Qt::black, false));
            const auto submitted = ms(t);
            const auto first = host->readback();
            const auto uploadAndSync = ms(t);
            QCOMPARE(first.size(), size);
            const auto uploads = host->stats().uploads;
            auto transform = QTransform::fromTranslate(20, 10);
            QImage cpu(size, back.format());
            t.restart();
            cpu.fill(Qt::black);
            QPainter p(&cpu);
            p.setTransform(transform);
            p.setRenderHint(QPainter::SmoothPixmapTransform);
            p.drawImage(0, 0, back);
            p.drawImage(0, 0, ink);
            p.end();
            const auto raster = ms(t);
            t.restart();
            QVERIFY(host->present({ back, ink }, transform, Qt::black, true));
            auto gpu = host->readback();
            const auto moved = ms(t);
            QCOMPARE(host->stats().uploads, uploads);
            gpu = gpu.convertToFormat(cpu.format());
            QCOMPARE(gpu.size(), size);
            int worst = 0;
            for (int y = 0; y < size.height(); ++y)
                for (int i = 0; i < size.width() * 4; ++i)
                    worst = std::max(
                        worst, std::abs(cpu.constScanLine(y)[i] - gpu.constScanLine(y)[i]));
            qInfo() << opts.api << size << "submit, cold+readback, CPU moved, reused+readback ms"
                    << submitted << uploadAndSync << raster << moved
                    << "resident bytes and max delta" << host->stats().resident << worst;
            QVERIFY(worst <= 1);
        }
    }
    void filtersAndMask()
    {
        if (!full)
            return;
        QImage img(1920, 1080, QImage::Format_ARGB32_Premultiplied);
        for (int y = 0; y < img.height(); ++y) {
            auto *row = reinterpret_cast<QRgb *>(img.scanLine(y));
            for (int x = 0; x < img.width(); ++x)
                row[x] = qPremultiply(qRgba(x % 256, y % 256, (x + y) % 256, (x ^ y) % 256));
        }
        using E = LayerEffect::Type;
        QElapsedTimer timer;
        for (auto [type, name] : { std::pair { E::Blur, "blur" },
                 std::pair { E::MotionBlur, "motion" }, std::pair { E::ColorAdjust, "colour" },
                 std::pair { E::Glow, "glow" }, std::pair { E::GradientMap, "gradient" } }) {
            auto result = img;
            LayerEffect e;
            e.type = type;
            e.params["brightness"] = 12;
            e.params["angle"] = 23;
            e.params["radius"] = 12;
            timer.start();
            Renderer::applyEffect(result, e, 1);
            const auto cost = ms(timer);
            QVERIFY(!result.isNull());
            qInfo() << "1080p ms" << name << cost << hash(result);
        }
        using K = filters::Kind;
        for (auto [kind, name] : { std::pair { K::Sharpen, "sharpen" },
                 std::pair { K::Unsharp, "unsharp" }, std::pair { K::Wave, "wave" } }) {
            filters::Settings options;
            options.kind = kind;
            timer.start();
            auto output = filters::process(img, options);
            const auto cost = ms(timer);
            QVERIFY2(!output.pixels.isNull(), qPrintable(output.error));
            qInfo() << "1080p ms" << name << cost << hash(output.pixels);
        }
        Document doc;
        doc.setSceneSettings(1920, 1080, 24, 2, Qt::white);
        auto &bitmap = doc.editableDrawing()->layer(ArtLayer::Line).bitmap;
        bitmap.origin = { -960, -540 };
        bitmap.image = img;
        LayerEffect effect;
        effect.type = E::Blur;
        effect.mask.emplace();
        effect.mask->art.bitmap = bitmap;
        doc.currentLayer()->effects.push_back(effect);
        timer.start();
        auto result = Renderer::renderFrame(doc.scene(), 0, 1, true);
        const auto cost = ms(timer);
        QVERIFY(!result.isNull());
        qInfo() << "1080p ms masked composite" << cost << hash(result);
    }
    void encode()
    {
        if (!full || io::findFfmpeg().isEmpty())
            return;
        QTemporaryDir dir;
        QImage img(1920, 1080, QImage::Format_RGBA8888);
        img.fill(Qt::blue);
        QElapsedTimer t;
        t.start();
        auto result = io::encodeMp4(io::findFfmpeg(), dir.filePath("test.mp4"), img.size(), 24, 24,
            { }, [&](int) { return img; });
        qInfo() << "24 static 1080p frames, encode and publish ms" << result.encoder << ms(t);
        QVERIFY2(result.ok, qPrintable(result.error));
    }
    void cleanupTestCase()
    {
#ifdef Q_OS_UNIX
        struct rusage r { };
        if (!getrusage(RUSAGE_SELF, &r))
            qInfo() << "peak ru_maxrss (OS units)" << r.ru_maxrss;
#endif
    }
};
QTEST_MAIN(TestGpuBenchmark)
#include "tst_gpu_benchmark.moc"
