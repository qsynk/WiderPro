#include "app/CommandRegistry.h"
#include "core/Document.h"
#include "render/filters/BitmapFilters.h"

#include <QApplication>
#include <QDialog>
#include <QTest>
#include <QTimer>

using namespace wp;
using namespace wp::filters;
class SharpenTest : public QObject {
    Q_OBJECT
    static QImage edge()
    {
        QImage image(7, 3, QImage::Format_ARGB32_Premultiplied);
        image.fill(qRgb(90, 90, 90));
        for (int y = 0; y < image.height(); ++y)
            image.setPixel(3, y, qRgb(150, 150, 150));
        return image;
    }
private slots:
    void response()
    {
        Settings s;
        s.kind = Kind::Sharpen;
        auto src = edge();
        auto out = process(src, s).pixels;
        QCOMPARE(qRed(out.pixel(3, 1)), 190);
        QCOMPARE(qRed(out.pixel(2, 1)), 70);
        QCOMPARE(out.pixel(0, 0), src.pixel(0, 0));
        s.kind = Kind::Unsharp;
        s.radius = 2;
        s.threshold = 15;
        out = process(src, s).pixels;
        QCOMPARE(qRed(out.pixel(3, 1)), 198);
        QCOMPARE(qRed(out.pixel(2, 1)), 90);
        s.threshold = 255;
        QCOMPARE(process(src, s).pixels, src);
        s.threshold = 0;
        s.strength = 0;
        QCOMPARE(process(src, s).pixels, src);
        s.strength = 501;
        QVERIFY(!process(src, s).error.isEmpty());
        s.strength = 100;
        s.radius = 0;
        QVERIFY(!process(src, s).error.isEmpty());
        s.radius = 32;
        std::atomic_bool cancel { true };
        QVERIFY(process(src, s, &cancel).pixels.isNull());
    }
    void alpha()
    {
        auto src = edge();
        src.fill(Qt::transparent);
        src.setPixel(3, 1, qRgba(80, 45, 16, 101));
        Settings s;
        s.strength = 500;
        s.threshold = 0;
        for (auto k : { Kind::Sharpen, Kind::Unsharp }) {
            s.kind = k;
            QCOMPARE(process(src, s).pixels, src);
        }
        src.setPixel(2, 1, qRgb(0, 255, 0));
        auto out = process(src, s).pixels;
        QCOMPARE(out.pixel(3, 1), qRgba(101, 0, 73, 101));
        QCOMPARE(out.pixel(1, 1), 0u);
    }
    void selectedHeldDrawing()
    {
        Document doc;
        auto *l = doc.currentLayer();
        auto name = doc.createDrawing(l->uid, 0);
        doc.setExposure(l->uid, { name, name }, "hold");
        auto bitmap = [&]() -> BitmapCanvas & {
            return doc.currentDrawing()->layer(doc.currentArtLayer()).bitmap;
        };
        bitmap() = { edge(), { -2, 0 }, .5 };
        l->transform.channel(Channel::PosX).setBaseValue(10);
        l->lockAlpha = true;
        SelectionMask mask;
        mask.origin = { 9, 0 };
        mask.scale = .5;
        mask.alpha = QImage(2, 3, QImage::Format_Alpha8);
        mask.alpha.fill(255);
        for (int y = 0; y < 3; ++y)
            mask.alpha.scanLine(y)[1] = 128;
        doc.setSelection(mask, "selection");
        doc.undoStack()->clear();
        QVERIFY(!checkTarget(doc).isEmpty());
        QVERIFY(checkTarget(doc, Kind::Sharpen).isEmpty());
        for (const auto &cmd : CommandRegistry::commands())
            if (cmd.id == "drawing.sharpen") {
                QTimer::singleShot(0, [] {
                    if (auto *dlg = qobject_cast<QDialog *>(QApplication::activeModalWidget()))
                        dlg->accept();
                });
                cmd.run(AppContext { &doc });
            }
        QCOMPARE(doc.undoStack()->count(), 1);
        QCOMPARE(qRed(bitmap().image().pixel(2, 1)), 70);
        QCOMPARE(qRed(bitmap().image().pixel(3, 1)), 170);
        QCOMPARE(qRed(bitmap().image().pixel(4, 1)), 90);
        auto changed = bitmap().image();
        doc.setCurrentFrame(1);
        QCOMPARE(bitmap().image(), changed);
        doc.undoStack()->undo();
        QCOMPARE(bitmap().image(), edge());
        doc.undoStack()->redo();
        QCOMPARE(bitmap().image(), changed);
        QVERIFY(doc.hasSelection());
    }
};
QTEST_MAIN(SharpenTest)
#include "tst_sharpen.moc"
