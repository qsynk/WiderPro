// Drawings, webtoons and slides brought into an animation.
#include "agent/Wpl.h"
#include "app/pageimport/PageImportCard.h"
#include "core/Document.h"
#include "core/PageImport.h"
#include "core/Pages.h"
#include "core/Scene.h"
#include "io/ProjectIO.h"
#include "render/Renderer.h"

#include <QListWidget>
#include <QTemporaryDir>
#include <QTest>

using namespace wp;
using pageimport::Arrange;

namespace {
const char *const kColours[] = { "#c03030", "#30a040", "#3050c0", "#c0a020", "#8030a0" };

// A strip of parts, each completely in its own colour.
std::unique_ptr<Scene> strip(int parts, int width = 400, int height = 1200)
{
    Document doc;
    auto scene = Scene::createDefault();
    scene->kind = ProjectKind::Webtoon;
    scene->width = width;
    scene->height = height;
    scene->setFrameCount(1);
    doc.resetScene(std::move(scene));
    for (int i = 0; i < parts; ++i) {
        if (i)
            doc.addPage(i - 1);
        agent::draw(doc, QStringLiteral("ly+ Colour vec\ncol %1\nR 0 0 1000 1000").arg(QLatin1String(kColours[i % 5])));
    }
    return doc.scene().snapshot();
}

void animation(Document &doc, int width = 1920, int height = 1080, int frames = 24)
{
    auto scene = Scene::createDefault();
    scene->width = width;
    scene->height = height;
    scene->setFrameCount(frames);
    doc.resetScene(std::move(scene));
}

QColor at(const Document &doc, int frame, double x, double y)
{
    const QImage image = Renderer::renderFrame(doc.scene(), frame, 0.25);
    return image.pixelColor(int(x * (image.width() - 1)), int(y * (image.height() - 1)));
}

bool near(const QColor &a, const QColor &b)
{
    return std::abs(a.red() - b.red()) < 12 && std::abs(a.green() - b.green()) < 12 && std::abs(a.blue() - b.blue()) < 12;
}
#define SHOWS(doc, frame, x, y, colour) \
    QVERIFY2(near(at(doc, frame, x, y), QColor(colour)), qPrintable(at(doc, frame, x, y).name() + " instead of " + QColor(colour).name()))
}

class TestPageImport : public QObject {
    Q_OBJECT
private slots:
    void oneAfterTheOther()
    {
        const auto from = strip(3);
        Document doc;
        animation(doc);
        pageimport::Options o;
        o.hold = 20;
        const auto r = pageimport::bring(doc, *from, o);
        QVERIFY2(r.ok(), qPrintable(r.error));
        QCOMPARE(r.pages, 3);
        QCOMPARE(r.end, 60);
        QCOMPARE(doc.scene().frameCount, 60);
        for (int i = 0; i < 3; ++i) {
            SHOWS(doc, i * 20, 0.5, 0.5, kColours[i]);
            SHOWS(doc, i * 20 + 19, 0.5, 0.5, kColours[i]);
            SHOWS(doc, i * 20 + 10, 0.02, 0.98, kColours[i]); // Over the full width
        }
        // A tall page moves from its top to its end, and not further. The camera
        // is left to the artist.
        const AnimatedValue &way = doc.scene().findLayer(r.groups[1])->transform.channel(Channel::PosY);
        QVERIFY(way.valueAt(20) > 1000);
        QCOMPARE(way.valueAt(39), -way.valueAt(20));
        QVERIFY(!doc.scene().camera.isAnimated());
        // One step, and the layers are still lines that can be changed.
        const Layer *group = doc.scene().findLayer(r.groups.first());
        QVERIFY(group && group->type == LayerType::Group);
        QCOMPARE(group->children.front()->drawings.begin()->second.layer(ArtLayer::Line).fills.size()
                + group->children.front()->drawings.begin()->second.layer(ArtLayer::Colour).fills.size(),
            1);
        doc.undoStack()->undo();
        QCOMPARE(doc.scene().frameCount, 24);
        QCOMPARE(doc.scene().root->children.size(), 1u);
        QVERIFY(!doc.undoStack()->canUndo());
        doc.undoStack()->redo();
        SHOWS(doc, 30, 0.5, 0.5, kColours[1]);
    }

    void aStripThatMovesPast()
    {
        const auto from = strip(40);
        Document doc;
        animation(doc, 1080, 1920);
        pageimport::Options o;
        o.arrange = Arrange::Strip;
        o.hold = 12;
        const auto r = pageimport::bring(doc, *from, o);
        QVERIFY2(r.ok(), qPrintable(r.error));
        QCOMPARE(r.pages, 40);
        QCOMPARE(r.end, 480);
        // At each hold the top of its page is the top of the picture.
        for (const int page : { 0, 1, 17, 37 }) {
            SHOWS(doc, page * 12, 0.5, 0.02, kColours[page % 5]);
            SHOWS(doc, page * 12, 0.5, 0.55, kColours[page % 5]);
        }
        SHOWS(doc, 479, 0.5, 0.98, kColours[39 % 5]); // Ends at the end
        SHOWS(doc, 479, 0.5, 0.02, kColours[39 % 5]);
        // Never a gap between two parts while it moves.
        for (int f = 0; f < 480; f += 7)
            for (const double y : { 0.0, 0.3, 0.6, 1.0 })
                QVERIFY2(at(doc, f, 0.5, y) != QColor(Qt::white), qPrintable(QStringLiteral("frame %1 at %2").arg(f).arg(y)));
        // Only what is near the camera is there.
        int most = 0;
        for (int f = 0; f < 480; f += 5) {
            int there = 0;
            for (const Layer *l : doc.scene().drawingLayers())
                there += !l->drawingNameAt(f).isEmpty();
            most = std::max(most, there);
        }
        QVERIFY2(most <= 4, qPrintable(QString::number(most)));
    }

    void eachPageAsASceneOfItsOwn()
    {
        const auto from = strip(3);
        Document doc;
        animation(doc);
        pageimport::Options o;
        o.arrange = Arrange::Scenes;
        o.hold = 30;
        o.pages = { pages::names(*from)[0], pages::names(*from)[2] };
        const auto r = pageimport::bring(doc, *from, o);
        QVERIFY2(r.ok(), qPrintable(r.error));
        QCOMPARE(r.pages, 2);
        QCOMPARE(doc.pages().size(), 3); // And the one that was there
        QCOMPARE(doc.scene().timelineName, o.pages[0]);
        QCOMPARE(doc.scene().frameCount, 30);
        SHOWS(doc, 0, 0.5, 0.5, kColours[0]);
        QVERIFY(doc.switchTimeline(o.pages[1]));
        SHOWS(doc, 29, 0.5, 0.5, kColours[2]);
        doc.undoStack()->undo();
        doc.undoStack()->undo();
        QCOMPARE(doc.pages().size(), 1);
    }

    void intoTheMiddleOfAnAnimation()
    {
        const auto from = strip(1, 800, 450);
        Document doc;
        animation(doc, 1920, 1080, 100);
        QVERIFY(!agent::draw(doc, "ly+ Mine vec\ncol #101010\nR 0 0 1000 1000").error);
        doc.exposeDrawing(doc.currentLayerUid(), 0, 99, doc.currentLayer()->drawingNameAt(0));
        pageimport::Options o;
        o.at = 40;
        o.hold = 10;
        const auto r = pageimport::bring(doc, *from, o);
        QVERIFY2(r.ok(), qPrintable(r.error));
        QCOMPARE(doc.scene().frameCount, 100);
        SHOWS(doc, 39, 0.5, 0.5, "#101010");
        SHOWS(doc, 40, 0.5, 0.5, kColours[0]);
        SHOWS(doc, 49, 0.5, 0.5, kColours[0]);
        SHOWS(doc, 50, 0.5, 0.5, "#101010");
        QVERIFY(!doc.scene().findLayer(r.groups.first())->transform.isAnimated()); // Nothing was too tall
    }

    void paletteColoursAndOwnPaperStay()
    {
        Document source;
        auto scene = Scene::createDefault();
        scene->kind = ProjectKind::Illustration;
        scene->width = scene->height = 500;
        scene->backgroundColor = QColor("#224466");
        Palette own;
        own.uid = newUid();
        own.name = "Hair";
        const ColorId hair = own.addSolid("Hair", QColor("#a06030"));
        scene->palettes.palettes.push_back(own);
        source.resetScene(std::move(scene));
        QVERIFY(!agent::draw(source, "ly+ A vec\ncol #a06030\nR 300 300 700 700").error);
        Document doc;
        animation(doc, 500, 500);
        pageimport::Options o;
        o.fit = pageimport::Fit::None;
        QVERIFY(pageimport::bring(doc, source.scene(), o).ok());
        SHOWS(doc, 0, 0.05, 0.05, "#224466");
        SHOWS(doc, 0, 0.5, 0.5, "#a06030");
        QVERIFY(doc.scene().palettes.resolve(hair));
        QVERIFY(doc.scene().palettes.findPalette(own.uid));

        // Saved and opened again it is the same.
        QTemporaryDir dir;
        QString error;
        QVERIFY2(io::saveScene(doc.scene(), dir.filePath("a.wpro"), &error), qPrintable(error));
        const auto back = io::loadScene(dir.filePath("a.wpro"), &error);
        QVERIFY2(back, qPrintable(error));
        QCOMPARE(Renderer::renderFrame(*back, 5, 0.5), Renderer::renderFrame(doc.scene(), 5, 0.5));
    }

    void theCardOffersWhatFits()
    {
        const std::shared_ptr<const Scene> from = strip(6);
        PageImportCard card(from, 24, true);
        QCOMPARE(card.list()->count(), 6);
        QCOMPARE(card.options().pages.size(), 6);
        QVERIFY(card.options().arrange == Arrange::Strip); // As it is read
        QCOMPARE(card.options().hold, 48);
        card.list()->item(1)->setCheckState(Qt::Unchecked);
        QCOMPARE(card.options().pages.size(), 5);
        QTRY_VERIFY(!card.list()->item(5)->icon().pixmap(64).toImage().allGray());
    }
};

QTEST_MAIN(TestPageImport)
#include "tst_page_import.moc"
