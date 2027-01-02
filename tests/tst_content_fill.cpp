#include "app/CommandRegistry.h"
#include "core/Document.h"
#include "render/filters/ContentFill.h"

#include <QTest>

using namespace wp;
using namespace wp::filters;

class ContentFillTest : public QObject {
    Q_OBJECT
    static SelectionMask area(int x, int y, int w, int h)
    {
        SelectionMask mask;
        mask.origin = QPointF(x, y);
        mask.alpha = QImage(w, h, QImage::Format_Alpha8);
        mask.alpha.fill(255);
        return mask;
    }

private slots:
    void recoverStripes()
    {
        QImage original(24, 20, QImage::Format_ARGB32_Premultiplied);
        for (int y = 0; y < original.height(); ++y)
            for (int x = 0; x < original.width(); ++x)
                original.setPixel(x, y, x % 2 ? qRgb(255, 0, 0) : qRgb(0, 0, 255));
        auto damaged = original;
        for (int y = 8; y < 12; ++y)
            for (int x = 8; x < 16; ++x)
                damaged.setPixel(x, y, qRgb(0, 255, 0));
        auto mask = area(8, 8, 8, 4);
        auto result = contentFill(damaged, mask, { });
        QVERIFY2(result.error.isEmpty(), qPrintable(result.error));
        QCOMPARE(result.pixels, original);
        QCOMPARE(contentFill(damaged, mask, { }).pixels, result.pixels);
    }
    void edgeAndFailures()
    {
        QImage src(10, 10, QImage::Format_ARGB32_Premultiplied);
        src.fill(qRgba(45, 23, 0, 60));
        auto damaged = src;
        damaged.setPixel(0, 0, 0);
        auto corner = area(0, 0, 1, 1);
        QCOMPARE(contentFill(damaged, corner, { }).pixels, src);
        std::atomic_bool cancel { true };
        QVERIFY(contentFill(src, corner, { }, &cancel).pixels.isNull());
        QVERIFY(!contentFill(src, { }, { }).error.isEmpty());
        QVERIFY(!contentFill(src, area(0, 0, 10, 10), { }).error.isEmpty());
        QVERIFY(!contentFill(src, area(10, 10, 1, 1), { }).error.isEmpty());
        QVERIFY(!contentFill(src, corner, QTransform::fromScale(0, 1)).error.isEmpty());
    }
    void heldDrawing()
    {
        Document doc;
        auto *l = doc.currentLayer();
        auto name = doc.createDrawing(l->uid, 0);
        doc.setExposure(l->uid, { name, name }, "hold");
        auto bitmap = [&]() -> BitmapCanvas & {
            return doc.currentDrawing()->layer(doc.currentArtLayer()).bitmap;
        };
        QImage src(8, 3, QImage::Format_ARGB32_Premultiplied);
        src.fill(Qt::white);
        src.setPixel(2, 1, qRgb(0, 0, 0));
        src.setPixel(3, 1, qRgb(0, 0, 0));
        bitmap() = { src, { -2, 0 }, .5 };
        l->transform.channel(Channel::PosX).setBaseValue(10);
        QVERIFY(!checkTarget(doc, Kind::ContentAware).isEmpty());
        auto mask = area(9, 0, 2, 3);
        mask.scale = .5;
        mask.alpha.scanLine(1)[1] = 128;
        doc.setSelection(mask, "selection");
        doc.undoStack()->clear();
        l->lockAlpha = true;
        QVERIFY(!checkTarget(doc, Kind::ContentAware).isEmpty());
        l->lockAlpha = false;
        QVERIFY(checkTarget(doc, Kind::ContentAware).isEmpty());
        for (const auto &cmd : CommandRegistry::commands())
            if (cmd.id == "drawing.contentAwareFill")
                cmd.run(AppContext { &doc });
        QCOMPARE(doc.undoStack()->count(), 1);
        auto expected = src;
        expected.setPixel(2, 1, qRgb(255, 255, 255));
        expected.setPixel(3, 1, qRgb(128, 128, 128));
        QCOMPARE(bitmap().image(), expected);
        doc.setCurrentFrame(1);
        QCOMPARE(bitmap().image(), expected);
        doc.undoStack()->undo();
        QCOMPARE(bitmap().image(), src);
        doc.undoStack()->redo();
        QCOMPARE(bitmap().image(), expected);
        QVERIFY(doc.hasSelection());
    }
};
QTEST_MAIN(ContentFillTest)
#include "tst_content_fill.moc"
