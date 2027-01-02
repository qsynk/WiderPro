// What typical projects take of a computer's memory. Each row prints the
// program's memory and who holds it; docs/PERF-PLAN.md has the table. Run one
// row at a time for clean numbers (tst_memory projects:empty), as memory that
// was once used is not all given back.

#include "app/MainWindow.h"
#include "canvas/CanvasView.h"
#include "core/Document.h"
#include "core/DrawingDelta.h"
#include "core/Scene.h"
#include "render/MachineMemory.h"
#include "render/PixelKeeper.h"

#include <QApplication>
#include <QElapsedTimer>
#include <QPainter>
#include <QTest>
#include <QUndoStack>

using namespace wp;

namespace {

// Memory of the packed pictures of drawings.
qint64 packedBytes(const Document &doc)
{
    qint64 bytes = 0;
    doc.scene().forEachLayer([&](Layer *l) {
        for (const auto &[name, drawing] : l->drawings)
            for (const ArtContent &art : drawing.art)
                if (art.bitmap.pixels.packed())
                    bytes += art.bitmap.pixels.packed()->bytes();
    });
    return bytes;
}

// `layers` layers, each with `drawings` cels whose painted part is `size`.
void paint(Document &doc, int width, int height, int layers, int drawings, const QSize &size)
{
    doc.setSceneSettings(width, height, 24, std::max(1, drawings), Qt::white);
    QVector<Uid> ids { doc.currentLayerUid() };
    while (ids.size() < layers)
        ids << doc.addLayer(LayerType::Drawing)->uid;
    for (int i = 0; i < ids.size(); ++i) {
        for (int d = 0; d < drawings; ++d) {
            const QString name = doc.createDrawing(ids[i], d);
            BitmapCanvas &b
                = doc.scene().findLayer(ids[i])->drawings.at(name).layer(ArtLayer::Line).bitmap;
            const QPointF at((i * 211 + d * 17) % std::max(1, width - size.width()) - width / 2.0,
                (i * 137 + d * 11) % std::max(1, height - size.height()) - height / 2.0);
            b.ensureCovers(QRectF(at, size));
            QPainter p(&b.edit());
            p.setBrush(QColor(40 * i % 255, 120, 200, 200));
            p.drawEllipse(QRectF(b.toPixel(at), size));
        }
    }
    doc.setCurrentFrame(0);
    doc.notifyLayersChanged();
}

qint64 pictureBytes(const Document &doc)
{
    qint64 bytes = 0;
    doc.scene().forEachLayer([&](Layer *l) {
        for (const auto &[name, drawing] : l->drawings)
            for (const ArtContent &art : drawing.art)
                bytes += qint64(art.bitmap.width()) * art.bitmap.height() * 4; // Unpacks nothing
    });
    return bytes;
}

} // namespace

class TestMemory : public QObject {
    Q_OBJECT

private slots:
    void projects_data()
    {
        QTest::addColumn<int>("width");
        QTest::addColumn<int>("height");
        QTest::addColumn<int>("layers");
        QTest::addColumn<int>("drawings");
        QTest::addColumn<QSize>("painted");
        QTest::addRow("empty") << 1920 << 1080 << 1 << 0 << QSize();
        // A4 at 300 dpi, thirty layers, each painted over a quarter of the sheet.
        QTest::addRow("illustration") << 2480 << 3508 << 30 << 1 << QSize(1240, 1754);
        QTest::addRow("webtoon") << 800 << 30000 << 100 << 1 << QSize(700, 1200);
        QTest::addRow("animation") << 1920 << 1080 << 5 << 100 << QSize(500, 500);
    }
    void projects()
    {
        QFETCH(int, width);
        QFETCH(int, height);
        QFETCH(int, layers);
        QFETCH(int, drawings);
        QFETCH(QSize, painted);
        MainWindow window;
        window.resize(1600, 900);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        Document &doc = *window.context().doc;
        QTest::qWait(200);
        const qint64 empty = machine::usedBytes();
        if (drawings)
            paint(doc, width, height, layers, drawings, painted);
        QTest::qWait(600);
        // Packing goes on in rounds: wait until it has come to rest.
        auto *keeper = window.findChild<PixelKeeper *>();
        QVERIFY(keeper);
        for (qint64 last = -1, held = keeper->unpackedBytes(); held != last;) {
            last = held;
            QTest::qWait(1500);
            held = keeper->unpackedBytes();
        }
        const qint64 now = machine::usedBytes();
        const qint64 pictures = pictureBytes(doc);
        const qint64 unpacked = keeper->unpackedBytes();
        qInfo("pictures %lld MB: unpacked %lld, packed into %lld, limit %lld", pictures >> 20, unpacked >> 20,
            packedBytes(doc) >> 20, keeper->limit() >> 20);
        qInfo("memory %lld MB: program %lld, pictures of drawings %lld, undo %lld, the rest %lld",
            now >> 20, empty >> 20, unpacked >> 20, DrawingDelta::memoryUsed() >> 20,
            (now - empty - unpacked - DrawingDelta::memoryUsed()) >> 20);
        QVERIFY(now > 0);
        // Beyond the drawings themselves, a project may take only so much.
        QVERIFY2(now - empty - unpacked - packedBytes(doc) < qint64(220) << 20, "caches have grown");
        doc.undoStack()->setClean();
    }

    // How long a packed cel takes to be there again.
    void unpackingTimes()
    {
        for (const QSize &size : { QSize(1920, 1080), QSize(3840, 2160) }) {
            QImage cel(size, QImage::Format_ARGB32_Premultiplied);
            cel.fill(0);
            {
                QPainter p(&cel);
                p.setRenderHint(QPainter::Antialiasing);
                p.setBrush(QColor(40, 120, 200, 200));
                for (int i = 0; i < 12; ++i)
                    p.drawEllipse(QRectF((i % 4) * size.width() / 4.0, (i / 4) * size.height() / 3.0,
                        size.width() / 5.0, size.height() / 4.0));
                p.setPen(QPen(Qt::black, 5));
                for (int i = 0; i < 40; ++i)
                    p.drawLine(0, i * size.height() / 40, size.width(), (39 - i) * size.height() / 40);
            }
            Pixels pixels(cel);
            QVERIFY(pixels.adopt(Pixels::pack(pixels.held(), pixels.key())));
            const qint64 packed = pixels.packed()->bytes();
            QElapsedTimer clock;
            clock.start();
            const int rounds = 20;
            for (int i = 0; i < rounds; ++i) {
                QVERIFY(!pixels.image().isNull());
                QVERIFY(pixels.release());
            }
            qInfo("%d x %d cel: %lld KB packed, unpacked in %.1f ms", size.width(), size.height(),
                packed >> 10, clock.nsecsElapsed() / 1e6 / rounds);
        }
    }

    // Short of memory, frames held ready are let go and no more are made, and
    // the canvas still shows the same.
    void cachesGiveWayWhenMemoryRunsLow()
    {
        Document doc;
        paint(doc, 640, 480, 6, 4, QSize(200, 200));
        CanvasView canvas(&doc);
        canvas.resize(320, 240);
        canvas.show();
        QVERIFY(QTest::qWaitForWindowExposed(&canvas));
        const auto visit = [&] {
            for (int f = 1; f < 4; ++f) {
                doc.setCurrentFrame(f);
                canvas.repaint();
            }
        };
        qputenv("WIDERPRO_LOW_MEMORY", "0");
        visit();
        QVERIFY(!canvas.cachedFrames().isEmpty());
        qputenv("WIDERPRO_LOW_MEMORY", "1");
        const int before = CanvasView::cacheMismatches();
        CanvasView::setCacheVerification(true);
        visit();
        CanvasView::setCacheVerification(false);
        QCOMPARE(CanvasView::cacheMismatches(), before);
        QVERIFY(canvas.cachedFrames().isEmpty());
        qunsetenv("WIDERPRO_LOW_MEMORY");
    }

    void framesAndCachesFollowTheComputer()
    {
        QVERIFY(machine::memoryBytes() > qint64(256) << 20);
        const qint64 total = machine::memoryBytes() >> 20;
        QVERIFY(machine::frameCacheMiB() <= std::max<qint64>(64, total / 4));
        QVERIFY(machine::usedBytes() > 0);
    }
};

QTEST_MAIN(TestMemory)
#include "tst_memory.moc"
