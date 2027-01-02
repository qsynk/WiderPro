// The brush studio: Cancel puts everything back and Done keeps it, shapes are
// drawn on its own sheet, and the test pad paints with the brush at once.

#include "core/BrushLibrary.h"
#include "core/BrushShapes.h"
#include "core/Document.h"
#include "panels/brushes/BrushStudio.h"
#include "panels/brushes/ShapeEditor.h"
#include "panels/brushes/TestPad.h"
#include "widgets/OptionsForm.h"

#include <QPushButton>
#include <QTemporaryDir>
#include <QTest>
#include <QToolButton>

using namespace wp;

namespace {

void click(QWidget *root, const char *name)
{
    auto *b = root->findChild<QAbstractButton *>(QLatin1String(name));
    QVERIFY2(b, name);
    b->click();
}

void drag(QWidget *w, const QPointF &from, const QPointF &to)
{
    QTest::mousePress(w, Qt::LeftButton, {}, from.toPoint());
    for (int i = 1; i <= 8; ++i) {
        const QPointF at = from + (to - from) * i / 8.0;
        QMouseEvent move(QEvent::MouseMove, at, w->mapToGlobal(at), Qt::NoButton, Qt::LeftButton, {});
        QCoreApplication::sendEvent(w, &move);
    }
    QTest::mouseRelease(w, Qt::LeftButton, {}, to.toPoint());
}

int painted(const QImage &img)
{
    int n = 0;
    for (int y = 0; y < img.height(); ++y)
        for (int x = 0; x < img.width(); ++x)
            n += qAlpha(img.pixel(x, y)) > 40;
    return n;
}

} // namespace

class TestBrushStudio : public QObject {
    Q_OBJECT

    QTemporaryDir m_dir;

private slots:
    void initTestCase() { BrushLibrary::instance()->setUserFolder(m_dir.path()); }

    void cancelPutsEverythingBack()
    {
        auto *lib = BrushLibrary::instance();
        const QString id = QStringLiteral("builtin.g-pen");
        const double was = lib->preset(id)->size;
        BrushStudio studio;
        studio.setPresetId(id);
        studio.show();
        auto *size = studio.findChild<SliderSpin *>(QStringLiteral("size"));
        size->setValue(was + 20);
        emit size->valueChanged(was + 20);
        studio.flush(); // As the canvas would see it while the window is open
        QCOMPARE(lib->preset(id)->size, was + 20);
        click(&studio, "studioCancel");
        QCOMPARE(lib->preset(id)->size, was);
        QVERIFY(!lib->isModifiedBuiltin(id));
        QVERIFY(!studio.isVisible());

        studio.show();
        emit size->valueChanged(was + 5);
        click(&studio, "studioDone");
        QCOMPARE(lib->preset(id)->size, was + 5);
        QVERIFY(lib->isModifiedBuiltin(id));
        // A changed brush, cancelled again, keeps the change made before.
        studio.setPresetId(id);
        studio.show();
        emit size->valueChanged(was + 50);
        studio.flush();
        QTest::keyClick(&studio, Qt::Key_Escape);
        QCOMPARE(lib->preset(id)->size, was + 5);
        lib->resetPreset(id);
    }

    void cancellingANewBrushRemovesIt()
    {
        auto *lib = BrushLibrary::instance();
        const QString id = lib->addPreset(lib->preset(QStringLiteral("builtin.g-pen"))->duplicate("New"));
        BrushStudio studio;
        studio.setPresetId(id, true);
        click(&studio, "studioCancel");
        QVERIFY(!lib->preset(id));
    }

    void aDrawnShapeBecomesTheTip()
    {
        auto *lib = BrushLibrary::instance();
        const QString id = lib->addPreset(lib->preset(QStringLiteral("builtin.g-pen"))->duplicate("Mine"));
        BrushStudio studio;
        studio.setPresetId(id);
        studio.resize(1000, 700);
        studio.show();
        studio.editShape();
        ShapeSheet *sheet = studio.shapeEditor()->sheet();
        QVERIFY(sheet->isVisible());
        sheet->setSymmetry(4);
        drag(sheet, sheet->toWidget({ 100, 100 }), sheet->toWidget({ 180, 150 }));
        QImage drawn = sheet->picture();
        QVERIFY(qGray(drawn.pixel(140, 125)) > 200);
        QVERIFY(qGray(drawn.pixel(511 - 140, 125)) > 200); // Mirrored
        QVERIFY(qGray(drawn.pixel(511 - 140, 511 - 125)) > 200);
        sheet->undo();
        QCOMPARE(qGray(sheet->picture().pixel(140, 125)), 0);
        sheet->redo();
        QCOMPARE(sheet->picture(), drawn);

        // A ring filled inside.
        sheet->setSymmetry(1);
        sheet->clear();
        sheet->setTool(ShapeSheet::Tool::Line);
        const QPointF corners[] = { { 150, 150 }, { 360, 150 }, { 360, 360 }, { 150, 360 }, { 150, 150 } };
        for (int i = 0; i < 4; ++i)
            drag(sheet, sheet->toWidget(corners[i]), sheet->toWidget(corners[i + 1]));
        sheet->setTool(ShapeSheet::Tool::Fill);
        drag(sheet, sheet->toWidget({ 250, 250 }), sheet->toWidget({ 250, 250 }));
        QVERIFY(qGray(sheet->picture().pixel(250, 250)) > 250);
        QCOMPARE(qGray(sheet->picture().pixel(60, 60)), 0);

        click(&studio, "shapeUse");
        studio.flush();
        const BrushPreset *p = lib->preset(id);
        QCOMPARE(p->tip.shape, BrushTip::Shape::Image);
        QVERIFY(qGray(p->tip.image.pixel(250, 250)) > 250);
    }

    void severalShapesCanBeAddedAndRemoved()
    {
        auto *lib = BrushLibrary::instance();
        const QString id = lib->addPreset(lib->preset(QStringLiteral("builtin.g-pen"))->duplicate("Many"));
        BrushStudio studio;
        studio.setPresetId(id);
        studio.addTipImage(brushShape(QStringLiteral("leaf")));
        studio.addTipImage(brushShape(QStringLiteral("maple")));
        studio.addTipImage(brushShape(QStringLiteral("petal")));
        studio.flush();
        QCOMPARE(lib->preset(id)->tip.imageCount(), 3);
        studio.removeTipImage(0);
        studio.flush();
        QCOMPARE(lib->preset(id)->tip.imageCount(), 2);
    }

    void thePadPaintsWithTheBrushAtOnce()
    {
        BrushStudio studio;
        studio.setPresetId(QStringLiteral("builtin.g-pen"));
        studio.resize(1000, 700);
        studio.show();
        TestPad *pad = studio.pad();
        QCOMPARE(painted(pad->drawing()), 0);
        drag(pad, { 30, 40 }, { 150, 90 });
        const int thin = painted(pad->drawing());
        QVERIFY(thin > 200);
        click(&studio, "clearPad");
        QCOMPARE(painted(pad->drawing()), 0);
        auto *size = studio.findChild<SliderSpin *>(QStringLiteral("size"));
        emit size->valueChanged(40);
        drag(pad, { 30, 40 }, { 150, 90 });
        QVERIFY(painted(pad->drawing()) > thin * 2);
        click(&studio, "studioCancel");
    }

    void thePageBecomesAShape()
    {
        Document doc;
        QVERIFY(ShapeEditor::fromPage(doc).isNull()); // Nothing drawn
        Layer *layer = doc.currentLayer();
        const QString name = doc.createDrawing(layer->uid, 0);
        doc.exposeDrawing(layer->uid, 0, 1, name);
        BitmapCanvas &art = layer->findDrawing(name)->art[int(ArtLayer::Line)].bitmap;
        art.setImage(QImage(100, 60, QImage::Format_ARGB32_Premultiplied));
        art.edit().fill(Qt::black);
        art.origin = { -50, -30 };
        const QImage shape = ShapeEditor::fromPage(doc);
        QCOMPARE(shape.size(), QSize(100, 100)); // Square around what is there
        QCOMPARE(qGray(shape.pixel(50, 50)), 255);
        QCOMPARE(qGray(shape.pixel(50, 5)), 0);
    }

    void grainsRepeatWithoutASeam()
    {
        for (const BrushPicture &g : brushGrains()) {
            const QImage &img = g.image;
            const int w = img.width();
            // The step over the edge is no larger than steps inside.
            double over = 0, inside = 0;
            for (int y = 0; y < img.height(); ++y) {
                over += std::abs(qGray(img.pixel(0, y)) - qGray(img.pixel(w - 1, y)));
                inside += std::abs(qGray(img.pixel(w / 2, y)) - qGray(img.pixel(w / 2 - 1, y)));
            }
            QVERIFY2(over < inside * 2.5 + img.height() * 12, qPrintable(g.id));
        }
    }
};

QTEST_MAIN(TestBrushStudio)
#include "tst_brush_studio.moc"
