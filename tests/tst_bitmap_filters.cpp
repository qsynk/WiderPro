#include "app/CommandRegistry.h"
#include "core/Document.h"
#include "render/filters/BitmapFilters.h"

#include <QApplication>
#include <QComboBox>
#include <QDialog>
#include <QSpinBox>
#include <QTest>
#include <QTimer>
using namespace wp;
using namespace wp::filters;

namespace {
QImage pattern()
{
    QImage image(41, 41, QImage::Format_ARGB32_Premultiplied);
    for (int y = 0; y < 41; ++y)
        for (int x = 0; x < 41; ++x)
            image.setPixelColor(x, y, QColor(5 * x, 5 * y, 0, 80 + x * 4));
    return image;
}
void prepare(Document &d)
{
    auto *l = d.scene().drawingLayers().first();
    d.setCurrentLayer(l->uid);
    auto name = d.createDrawing(l->uid, 0);
    d.setExposure(l->uid, { name, name }, "test");
    auto &art = d.currentDrawing()->layer(d.currentArtLayer());
    art.bitmap = { pattern(), { -8, 12 }, .5 };
    art.strokes.append(VectorStroke { });
    d.undoStack()->clear();
}
}
class TestBitmapFilters : public QObject {
    Q_OBJECT
private slots:
    void discAndDepth()
    {
        QImage impulse(9, 9, QImage::Format_ARGB32_Premultiplied);
        impulse.fill(0);
        impulse.setPixelColor(4, 4, Qt::red);
        Settings s;
        s.radius = 2;
        auto result = process(impulse, s);
        QVERIFY(result.error.isEmpty());
        QCOMPARE(qAlpha(result.pixels.pixel(4, 4)), 20);
        QCOMPARE(qAlpha(result.pixels.pixel(6, 4)), 20);
        QCOMPARE(qAlpha(result.pixels.pixel(6, 6)), 0);
        s.depth = QImage(3, 3, QImage::Format_RGB32);
        s.depth.fill(Qt::white);
        s.focus = 0;
        s.depth.setPixelColor(1, 1, Qt::black);
        auto mapped = process(impulse, s).pixels;
        QCOMPARE(mapped.pixel(4, 4), impulse.pixel(4, 4));
        QCOMPARE(qAlpha(mapped.pixel(6, 4)), 20);
        s.radius = 0;
        QCOMPARE(process(impulse, s).pixels, impulse);
    }
    void distortions()
    {
        auto in = pattern();
        for (auto kind :
            { Kind::Wave, Kind::Ripple, Kind::Twirl, Kind::Pinch, Kind::Polar, Kind::FishEye }) {
            Settings s;
            s.kind = kind;
            s.amount = 0;
            QCOMPARE(process(in, s).pixels, in);
            for (int a : { -100, 100 }) {
                s.amount = a;
                auto out = process(in, s).pixels;
                QCOMPARE(out.size(), in.size());
                QVERIFY(out != in);
                for (int y = 0; y < out.height(); ++y)
                    for (int x = 0; x < out.width(); ++x) {
                        auto v = out.pixel(x, y);
                        QVERIFY(qRed(v) <= qAlpha(v) && qGreen(v) <= qAlpha(v));
                    }
            }
        }
        Settings wave;
        wave.kind = Kind::Wave;
        wave.wavelength = 8;
        wave.amount = 100;
        QCOMPARE(process(in, wave).pixels.pixel(8, 2), in.pixel(12, 2));
    }
    void edgeAware()
    {
        QImage input(10, 9, QImage::Format_RGB32);
        input.fill(Qt::black);
        for (int y = 0; y < input.height(); ++y)
            for (int x = 5; x < 10; ++x)
                input.setPixelColor(x, y, Qt::white);
        input.setPixelColor(2, 4, QColor(25, 25, 25));
        Settings s;
        s.kind = Kind::Smooth;
        s.smoothing = 100;
        s.factor = 3;
        auto out = process(input, s).pixels;
        QCOMPARE(out.size(), QSize(30, 27));
        QVERIFY(qRed(out.pixel(7, 13)) < 15);
        QVERIFY(qRed(out.pixel(13, 13)) < 10);
        QVERIFY(qRed(out.pixel(16, 13)) > 245);
    }
    void photos()
    {
        QImage img(64, 64, QImage::Format_RGB32);
        img.fill(Qt::white);
        for (int y = 0; y < 64; ++y)
            for (int x = 0; x < 32; ++x)
                img.setPixelColor(x, y, QColor(128, 128, 128));
        Settings s;
        s.kind = Kind::Lines;
        auto ink = process(img, s).pixels;
        QCOMPARE(qAlpha(ink.pixel(31, 10)), 255);
        QCOMPARE(qAlpha(ink.pixel(15, 10)), 0);
        s.kind = Kind::Tones;
        auto tones = process(img, s).pixels;
        QCOMPARE(qAlpha(tones.pixel(48, 12)), 0);
        int total = 0;
        for (int y = 0; y < 64; ++y)
            for (int x = 0; x < 30; ++x)
                total += qAlpha(tones.pixel(x, y));
        QVERIFY(total / (30 * 64) > 100 && total / (30 * 64) < 155);
    }
    void limits()
    {
        Settings s;
        std::atomic_bool cancel { true };
        QVERIFY(process(pattern(), s, &cancel).pixels.isNull());
        QVERIFY(!process({ }, s).error.isEmpty());
        s.radius = 33;
        QVERIFY(!process(pattern(), s).error.isEmpty());
        s.radius = 1;
        s.kind = Kind::Smooth;
        s.factor = 4;
        QVERIFY(!process(QImage(9000, 1, QImage::Format_RGB32), s).error.isEmpty());
    }
    void edit()
    {
        Document doc;
        prepare(doc);
        auto bitmap = [&] { return doc.currentDrawing()->layer(doc.currentArtLayer()).bitmap; };
        auto initial = bitmap();
        Settings s;
        s.kind = Kind::Smooth;
        auto result = process(initial.image(), s);
        doc.currentLayer()->locked = true;
        QVERIFY(!filters::apply(doc, result, "test"));
        doc.currentLayer()->locked = false;
        QVERIFY(filters::apply(doc, result, "test"));
        QCOMPARE(doc.undoStack()->count(), 1);
        QCOMPARE(bitmap().bounds(), initial.bounds());
        QCOMPARE(bitmap().size(), QSize(82, 82));
        QCOMPARE(bitmap().scale, .25);
        doc.setCurrentFrame(1);
        QCOMPARE(bitmap().image(), result.pixels);
        QCOMPARE(doc.currentDrawing()->layer(doc.currentArtLayer()).strokes.size(), 1);
        doc.undoStack()->undo();
        QCOMPARE(bitmap().image(), initial.image());
        doc.undoStack()->redo();
        QCOMPARE(bitmap().image(), result.pixels);
    }
    void dialogs()
    {
        Document doc;
        prepare(doc);
        int count = 0;
        for (const auto &cmd : CommandRegistry::commands()) {
            // Content-aware fill runs directly on the selection (tst_content_fill).
            if (cmd.menu != "Drawing/Bitmap Filters" || cmd.id == "drawing.contentAwareFill")
                continue;
            bool opened = false;
            QTimer::singleShot(30, [&] {
                auto *dlg = qobject_cast<QDialog *>(QApplication::activeModalWidget());
                if (!dlg)
                    return;
                opened = dlg->findChild<QSpinBox *>() != nullptr;
                if (auto *combo = dlg->findChild<QComboBox *>())
                    combo->setCurrentIndex(combo->count() - 1);
                if (cmd.id == "drawing.smartSmoothing")
                    dlg->accept();
                else
                    dlg->reject();
            });
            cmd.run(AppContext { &doc });
            QVERIFY(opened);
            ++count;
        }
        QCOMPARE(count, 6);
        QCOMPARE(doc.undoStack()->count(), 1);
    }
};
QTEST_MAIN(TestBitmapFilters)
#include "tst_bitmap_filters.moc"
