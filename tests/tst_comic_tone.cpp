#include "agent/Wpl.h"
#include "comic/Tone.h"
#include "core/Document.h"
#include "core/Scene.h"
#include "io/ProjectIO.h"
#include "render/Renderer.h"

#include <QPainter>
#include <QTemporaryDir>
#include <QTest>
#include <QUndoStack>

using namespace wp;
using namespace wp::comic;

namespace {

constexpr int kSide = 400;

// A page with one layer painted in an even grey.
void paintGrey(Document &doc, int grey)
{
    doc.scene().width = doc.scene().height = kSide;
    doc.scene().backgroundColor = Qt::white;
    Layer *layer = doc.currentLayer();
    Drawing d;
    d.name = QStringLiteral("1");
    BitmapCanvas &bc = d.layer(ArtLayer::Line).bitmap;
    bc.setImage(QImage(kSide, kSide, QImage::Format_ARGB32_Premultiplied));
    bc.edit().fill(QColor(grey, grey, grey));
    bc.origin = doc.scene().cameraRect().topLeft();
    doc.setDrawing(layer->uid, d, "Grey");
    doc.exposeDrawing(layer->uid, 0, 0, d.name);
}

double darkness(const QImage &img, const QRect &area)
{
    double sum = 0;
    for (int y = area.top(); y <= area.bottom(); ++y)
        for (int x = area.left(); x <= area.right(); ++x)
            sum += 255 - qGray(img.pixel(x, y));
    return sum / (255.0 * area.width() * area.height());
}

// The share of pixels that are neither paper nor ink.
double between(const QImage &img)
{
    int n = 0;
    for (int y = 0; y < img.height(); ++y)
        for (int x = 0; x < img.width(); ++x)
            n += qGray(img.pixel(x, y)) > 40 && qGray(img.pixel(x, y)) < 215;
    return double(n) / (img.width() * img.height());
}

} // namespace

class TestComicTone : public QObject {
    Q_OBJECT
private slots:
    void greyPaintBecomesAsMuchInkInEveryPattern_data()
    {
        QTest::addColumn<int>("pattern");
        QTest::addColumn<int>("grey");
        const QStringList names = Tone::patternIds();
        for (int p = 0; p < names.size(); ++p)
            for (int grey : { 230, 180, 128, 60 })
                QTest::addRow("%s %d", qPrintable(names[p]), grey) << p << grey;
    }
    void greyPaintBecomesAsMuchInkInEveryPattern()
    {
        QFETCH(int, pattern);
        QFETCH(int, grey);
        Document doc;
        paintGrey(doc, grey);
        Tone tone;
        tone.pattern = Tone::Pattern(pattern);
        tone.lpi = 35; // Cells of 10 px
        setTone(doc, doc.currentLayerUid(), tone);
        const QImage img = Renderer::renderFrame(doc.scene(), 0);
        const double wanted = 1 - grey / 255.0;
        QVERIFY2(std::abs(darkness(img, img.rect()) - wanted) < 0.03,
            qPrintable(QString::number(darkness(img, img.rect()))));
        // A screen of ink and paper, not a blur.
        if (tone.pattern != Tone::Pattern::Sand)
            QVERIFY2(between(img) < 0.35, qPrintable(QString::number(between(img))));
    }

    void staysSharpAtEverySizeAndNeverSwims()
    {
        Document doc;
        paintGrey(doc, 128);
        Tone tone;
        tone.lpi = 60; // Cells of under 6 px
        setTone(doc, doc.currentLayerUid(), tone);
        const QImage large = Renderer::renderFrame(doc.scene(), 0, 3.0);
        QVERIFY2(between(large) < 0.2, qPrintable(QString::number(between(large))));
        // Too small to show dots: one even grey, no rings or bands.
        const QImage small = Renderer::renderFrame(doc.scene(), 0, 0.25);
        int low = 255, high = 0;
        for (int y = 1; y < small.height() - 1; ++y)
            for (int x = 1; x < small.width() - 1; ++x) {
                low = std::min(low, qGray(small.pixel(x, y)));
                high = std::max(high, qGray(small.pixel(x, y)));
            }
        QVERIFY2(high - low <= 2, qPrintable(QStringLiteral("%1..%2").arg(low).arg(high)));
    }

    void evenDensityIgnoresTheShadeOfThePaint()
    {
        Document doc;
        paintGrey(doc, 0);
        Tone tone;
        tone.density = 25;
        tone.lpi = 35;
        setTone(doc, doc.currentLayerUid(), tone);
        const QImage img = Renderer::renderFrame(doc.scene(), 0);
        QVERIFY(std::abs(darkness(img, img.rect()) - 0.25) < 0.02);
        doc.undoStack()->undo();
        QVERIFY(darkness(Renderer::renderFrame(doc.scene(), 0), img.rect()) > 0.99);
    }

    void aSelectionIsFilledWithANewToneLayer()
    {
        Document doc;
        doc.scene().width = doc.scene().height = kSide;
        doc.scene().backgroundColor = Qt::white;
        QPainterPath half;
        half.addRect(-200, -200, 200, 400);
        doc.setSelection(SelectionMask::fromPath(half), "Select");
        Tone tone;
        tone.lpi = 35;
        const int layers = doc.scene().layersInOrder().size();
        const Uid uid = addToneLayer(doc, tone, 30);
        QVERIFY(uid);
        QCOMPARE(doc.scene().layersInOrder().size(), layers + 1);
        const QImage img = Renderer::renderFrame(doc.scene(), 0);
        QVERIFY(std::abs(darkness(img, QRect(0, 0, 200, 400)) - 0.3) < 0.03);
        QCOMPARE(darkness(img, QRect(200, 0, 200, 400)), 0.0);
    }

    void aClientMakesAToneLayer()
    {
        Document doc;
        doc.scene().backgroundColor = Qt::white;
        auto r = agent::draw(doc, "ly+ Shade ras\ntone dots lpi=40 angle=30\ncol #808080\nR 0 0 1000 1000");
        QVERIFY2(!r.error, qPrintable(r.text));
        const auto tone = toneOf(*doc.currentLayer());
        QVERIFY(tone);
        QCOMPARE(tone->lpi, 40.0);
        const QImage img = Renderer::renderFrame(doc.scene(), 0);
        QVERIFY(std::abs(darkness(img, img.rect()) - 0.5) < 0.03);
        QVERIFY(between(img) < 0.35);
        QVERIFY(!agent::draw(doc, "tone off").error);
        QVERIFY(!toneOf(*doc.currentLayer()));
        QVERIFY(agent::draw(doc, "tone stripes").error);
    }

    void toneSurvivesSaving()
    {
        Document doc;
        paintGrey(doc, 128);
        Tone tone;
        tone.pattern = Tone::Pattern::Lines;
        tone.angle = 20;
        tone.lpi = 30;
        tone.colour = QColor("#203080");
        setTone(doc, doc.currentLayerUid(), tone);
        QTemporaryDir dir;
        const QString path = dir.filePath("t.wpro");
        QString error;
        QVERIFY2(io::saveScene(doc.scene(), path, &error), qPrintable(error));
        auto scene = io::loadScene(path, &error);
        QVERIFY2(scene, qPrintable(error));
        QCOMPARE(Renderer::renderFrame(*scene, 0), Renderer::renderFrame(doc.scene(), 0));
    }
};

QTEST_MAIN(TestComicTone)
#include "tst_comic_tone.moc"
