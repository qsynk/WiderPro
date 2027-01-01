#include "core/Document.h"
#include "core/TextSource.h"
#include "io/ProjectIO.h"
#include "lettering/Lettering.h"
#include "lettering/Styles.h"
#include "render/Renderer.h"

#include <QTemporaryDir>
#include <QTest>
#include <QTransform>

using namespace wp;
using namespace wp::lettering;

namespace {

const char *const kSpeech = "I told you yesterday that the bridge is closed, and nobody in the whole "
                            "village will row you across before the water goes down.";

Balloon balloon(const QString &text, Shape shape = Shape::Oval)
{
    Balloon b = plainLook();
    b.id = newId();
    b.shape = shape;
    b.size = { 300, 200 };
    b.tails = startTails(shape, b.size);
    b.text = text;
    return b;
}

// The share of the letters' points that lie within the body.
int outside(const Made &made)
{
    int count = 0;
    const auto polygons = made.letters.toSubpathPolygons();
    for (const QPolygonF &polygon : polygons)
        for (const QPointF &p : polygon)
            if (!made.body.contains(p))
                ++count;
    return count;
}

const FillRegion *part(const ArtContent &art, const QString &id, const char *name)
{
    for (const FillRegion &f : art.fills)
        if (balloonId(f) == id && f.textSource.value("part").toString() == QLatin1String(name))
            return &f;
    return nullptr;
}

} // namespace

class TestLettering : public QObject {
    Q_OBJECT
private slots:
    void noLetterLeavesTheOutline_data()
    {
        QTest::addColumn<int>("shape");
        for (int i = 0; i < int(Shape::None); ++i)
            QTest::newRow(qPrintable(shapeId(Shape(i)))) << i;
    }
    void noLetterLeavesTheOutline()
    {
        QFETCH(int, shape);
        for (const Fit fit : { Fit::Balloon, Fit::Text }) {
            Balloon b = balloon(QString::fromLatin1(kSpeech), Shape(shape));
            b.fit = fit;
            b.smallest = 6;
            const Made made = make(b);
            QVERIFY(!made.overflow);
            QVERIFY(!made.letters.isEmpty());
            QCOMPARE(outside(made), 0);
            if (fit == Fit::Balloon) {
                QVERIFY(made.size.width() >= b.size.width());
                QCOMPARE(made.textSize, b.style.size);
            } else {
                QCOMPARE(made.size, b.size);
                QVERIFY(made.textSize <= b.style.size);
            }
        }
    }

    void fittingGrowsShrinksOrReports()
    {
        Balloon b = balloon(QString::fromLatin1(kSpeech) + QString::fromLatin1(kSpeech));
        b.fit = Fit::Balloon;
        const Made grown = make(b);
        QVERIFY(grown.size.width() > b.size.width() + 20);
        b.fit = Fit::Text;
        b.smallest = 5;
        const Made shrunk = make(b);
        QVERIFY(shrunk.textSize < b.style.size - 3);
        QVERIFY(!shrunk.overflow);
        b.fit = Fit::Off;
        QVERIFY(make(b).overflow);
        // Short words keep the size and the balloon.
        b = balloon("Oh.");
        QCOMPARE(make(b).size, b.size);
        // One endless word still stays inside.
        b = balloon(QString(80, QLatin1Char('a')));
        QCOMPARE(outside(make(b)), 0);
    }

    void anOvalGivesTheMiddleMoreRoom()
    {
        TextStyle style;
        style.size = 20;
        const Region oval { true, 150, 120 };
        const Typeset set = setType(QString::fromLatin1(kSpeech), style, &oval);
        QVERIFY(set.lines.size() >= 3);
        QVERIFY(set.lines[set.lines.size() / 2].size() > set.lines.first().size());
    }

    void bodyAndTailsAreOneLine()
    {
        for (const Shape shape : { Shape::Oval, Shape::Round, Shape::Burst, Shape::Wavy, Shape::Whisper }) {
            QVector<Tail> tails = startTails(shape, { 300, 200 });
            tails << Tail { { 260, -40 }, -25, 30 };
            const QPainterPath body = bodyPath(shape, { 300, 200 }, tails);
            QCOMPARE(body.toSubpathPolygons().size(), 1);
            QVERIFY(body.boundingRect().bottom() >= tails.first().tip.y() - 2); // Reaches the tip
            QVERIFY(body.boundingRect().right() >= 259);
        }
        // A thought has bubbles instead.
        QVERIFY(bodyPath(Shape::Cloud, { 300, 200 }, { Tail { { 0, 240 }, 0, 40 } }).toSubpathPolygons().size() > 2);
    }

    void savedLoadedAndChanged()
    {
        Document doc;
        const Uid layer = doc.currentLayerUid();
        doc.createDrawing(layer, 0);
        Drawing *d = doc.currentDrawing();
        ArtContent &art = d->layer(ArtLayer::Line);
        Balloon b = balloon("Old words");
        b.style.tracking = 5;
        b.style.upper = true;
        put(art, b, QTransform::fromTranslate(100, 50));
        const Uid letters = lettersOf(art, b.id);
        const QVector<FillRegion> drawn = art.fills;
        const auto picture = [&doc]() {
            return Renderer::renderFrame(doc.scene(), 0);
        };
        const QImage before = picture();
        QTemporaryDir tmp;
        const QString path = tmp.filePath("balloon.wpro");
        QVERIFY(io::saveScene(doc.scene(), path));
        auto scene = io::loadScene(path);
        QVERIFY(scene);
        doc.resetScene(std::move(scene));
        doc.setCurrentLayer(layer);
        ArtContent &loaded = doc.currentDrawing()->layer(ArtLayer::Line);
        // Exports and thumbnails draw these same shapes.
        QCOMPARE(loaded.fills.size(), drawn.size());
        for (qsizetype i = 0; i < drawn.size(); ++i) {
            QCOMPARE(loaded.fills[i].path.fillRule(), drawn[i].path.fillRule());
            QCOMPARE(loaded.fills[i].color, drawn[i].color);
        }
        // Files keep three decimals, so an edge pixel may differ by a hair.
        const QImage now = picture();
        int worst = 0;
        for (int y = 0; y < now.height(); ++y)
            for (int x = 0; x < now.width(); ++x)
                worst = std::max(worst, std::abs(qGray(now.pixel(x, y)) - qGray(before.pixel(x, y))));
        QVERIFY2(worst < 16, qPrintable(QString::number(worst)));
        QTransform at;
        auto again = balloonOf(loaded, b.id, &at);
        QVERIFY(again);
        QCOMPARE(again->text, b.text);
        QCOMPARE(again->style.tracking, 5.0);
        QVERIFY(again->style.upper);
        QCOMPARE(again->tails.size(), 1);
        QCOMPARE(at, QTransform::fromTranslate(100, 50));
        const auto count = loaded.fills.size();
        QVERIFY(setWords(loaded, b.id, "New words"));
        QCOMPARE(loaded.fills.size(), count);
        QCOMPARE(lettersOf(loaded, b.id), letters); // The same object for whoever holds its number
        QCOMPARE(balloonOf(loaded, b.id)->text, QString("New words"));
        QCOMPARE(words(loaded).size(), 1);
        QCOMPARE(words(loaded).first().id, b.id);
    }

    void movedWithTheSelection()
    {
        ArtContent art;
        const Balloon b = balloon("Here");
        put(art, b, {});
        for (FillRegion &f : art.fills)
            typeset::transform(f, QTransform::fromTranslate(40, 7));
        QVERIFY(setWords(art, b.id, "There"));
        QVERIFY(bounds(art, b.id).center().x() > 20);
        QCOMPARE(hit(art, { 40, 7 }), b.id);
    }

    void linkedHaveOneOutline()
    {
        ArtContent art;
        const Balloon a = balloon("First"), b = balloon("Second");
        put(art, a, {});
        put(art, b, QTransform::fromTranslate(230, 90));
        QCOMPARE(overlapping(art, b.id), a.id);
        const auto alone = art.fills.size();
        QVERIFY(link(art, a.id, b.id));
        QVERIFY(art.fills.size() < alone);
        QVERIFY(!part(art, b.id, "line"));
        const FillRegion *body = part(art, a.id, "fill");
        QVERIFY(body);
        QVERIFY(body->path.contains(QPointF(230, 90)) && body->path.contains(QPointF(0, 0)));
        // Changing one keeps them together.
        QVERIFY(setWords(art, b.id, "Second, changed"));
        QVERIFY(!part(art, b.id, "fill"));
        QCOMPARE(whole(art, { lettersOf(art, b.id) }).size(), art.fills.size());
        unlink(art, b.id);
        QCOMPARE(art.fills.size(), alone);
        QVERIFY(part(art, b.id, "line") && part(art, a.id, "line"));
        QVERIFY(link(art, a.id, b.id));
        remove(art, a.id);
        QCOMPARE(balloons(art), QStringList { b.id });
        QVERIFY(part(art, b.id, "fill"));
        QVERIFY(balloonOf(art, b.id)->link.isEmpty());
    }

    void copiesStandOnTheirOwn()
    {
        ArtContent art;
        const Balloon a = balloon("One");
        put(art, a, {});
        const QString copy = duplicate(art, a.id, QTransform::fromTranslate(50, 50));
        QVERIFY(!copy.isEmpty() && copy != a.id);
        QCOMPARE(balloons(art).size(), 2);
        // Pasted parts with a used name get a new one.
        QSet<Uid> added;
        const auto fills = art.fills;
        for (FillRegion f : fills)
            if (balloonId(f) == a.id) {
                f.uid = newUid();
                added.insert(f.uid);
                art.fills << f;
            }
        adopt(art, added);
        QCOMPARE(balloons(art).size(), 3);
        remove(art, a.id);
        QCOMPARE(balloons(art).size(), 2);
    }

    void koreanFindsAFont()
    {
        const QString korean = QString::fromUtf8("\xec\x95\x88\xeb\x85\x95\xed\x95\x98\xec\x84\xb8\xec\x9a\x94");
        TextStyle style;
        style.size = 30;
        if (!missingGlyphs(korean, style).isEmpty())
            QSKIP("no font with Korean here");
        const Made made = make(balloon(korean));
        QVERIFY(made.missing.isEmpty());
        QVERIFY(made.letters.boundingRect().width() > 90);
        QCOMPARE(outside(made), 0);
    }

    void glyphsNoFontHasAreNamed()
    {
        TextStyle style;
        const QString nothing = QString::fromUcs4(U"\U000FFFF0");
        QCOMPARE(missingGlyphs("a " + nothing, style), nothing);
    }

    void stylesAreKept()
    {
        PaletteList palettes;
        Balloon look = plainLook();
        look.shape = Shape::Wavy;
        saveStyle("Ghost", look, palettes);
        const auto all = styles();
        QCOMPARE(all.last().name, QString("Ghost"));
        QCOMPARE(all.last().look.shape, Shape::Wavy);
        QVERIFY(all.size() >= 7);
        removeStyle("Ghost");
        QCOMPARE(styles().size(), all.size() - 1);
    }
};
QTEST_MAIN(TestLettering)
#include "tst_lettering.moc"
