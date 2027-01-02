#include "app/CelReferences.h"
#include "app/CommandRegistry.h"
#include "canvas/CanvasView.h"
#include "io/ProjectIO.h"
#include "io/episode/Episode.h"
#include "render/Renderer.h"

#include <QApplication>
#include <QComboBox>
#include <QDialog>
#include <QFile>
#include <QJsonArray>
#include <QPainter>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>

using namespace wp;

class TestCelReferences : public QObject {
    Q_OBJECT
    using Mode = CelPlayback::Mode;
    static Layer *setup(Document &doc)
    {
        doc.setSceneSettings(80, 60, 24, 6, Qt::white);
        auto *l = doc.currentLayer();
        l->drawings.clear();
        for (auto color : { QColor(Qt::red), QColor(Qt::blue) }) {
            Drawing d;
            d.name = color == Qt::red ? "A" : "B";
            auto &b = d.layer(ArtLayer::Colour).bitmap;
            b.origin = { -5, -5 };
            b.setImage(QImage(10, 10, QImage::Format_ARGB32_Premultiplied));
            b.edit().fill(color);
            l->drawings[d.name] = d;
        }
        l->exposure = { "A", "A", "B", "", "B", "B" };
        doc.undoStack()->clear();
        return l;
    }
    static QImage overlay(Document &doc)
    {
        QImage image(80, 60, QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::transparent);
        QPainter painter(&image);
        painter.translate(40, 30);
        references::paint(painter, doc);
        painter.end();
        return image;
    }
private slots:
    void initTestCase() { QStandardPaths::setTestModeEnabled(true); }
    void lightTable()
    {
        Document doc;
        auto *l = setup(doc);
        const auto original = Renderer::renderFrame(doc.scene(), 0);
        const auto ref = references::capture(doc.scene(), l, 2);
        QCOMPARE(ref.size(), QSize(80, 60));
        QCOMPARE(ref.pixelColor(40, 30), QColor(Qt::blue));
        QVERIFY(references::apply(doc, { { "blue", ref, .5, true } }).isEmpty());
        QVERIFY(doc.viewOptions().lightTable);
        QCOMPARE(doc.currentDrawing()->references.size(), 1);
        QCOMPARE(overlay(doc).pixelColor(40, 30).blue(), 255);
        // Compare with the platform's 50% raster blend (SIMD rounding varies).
        QImage expected(ref.size(), QImage::Format_ARGB32_Premultiplied);
        expected.fill(Qt::transparent);
        QPainter painter(&expected);
        painter.setOpacity(.5);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        painter.drawImage(QRectF(expected.rect()), ref);
        painter.end();
        QCOMPARE(overlay(doc), expected);
        QCOMPARE(Renderer::renderFrame(doc.scene(), 0), original);
        doc.setCurrentFrame(1);
        QVERIFY(overlay(doc).pixelColor(40, 30).alpha() > 0);
        doc.setCurrentFrame(2);
        QCOMPARE(overlay(doc).pixelColor(40, 30).alpha(), 0);
        doc.setCurrentFrame(0);
        doc.undoStack()->undo();
        QVERIFY(doc.currentDrawing()->references.isEmpty());
        doc.undoStack()->redo();
        auto restored = io::sceneFromJson(io::sceneToJson(doc.scene()));
        QVERIFY(restored);
        const auto *layer = restored->findLayer(l->uid);
        QVERIFY(layer && layer->drawingAt(0));
        const auto &saved = layer->drawingAt(0)->references;
        QCOMPARE(saved.size(), 1);
        QCOMPARE(saved.front().image, ref);
        QCOMPARE(saved.front().label, QString("blue"));
        QCOMPARE(saved.front().opacity, .5);
        QVERIFY(!references::apply(doc, QVector<CelReference>(9, { "x", ref })).isEmpty());
        QVERIFY(!references::apply(doc, { { "bad", { } } }).isEmpty());
        QCOMPARE(doc.currentDrawing()->references.size(), 1);
        QVERIFY(references::apply(doc, { { "blue", ref, 1., false } }).isEmpty());
        QCOMPARE(overlay(doc).pixelColor(40, 30).alpha(), 0);
    }
    void imageFile()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QImage image(2400, 1200, QImage::Format_RGB32);
        image.fill(Qt::green);
        const auto path = dir.filePath("source.png");
        QVERIFY(image.save(path));
        QImage out;
        QVERIFY(references::readImage(path, &out).isEmpty());
        QCOMPARE(out.size(), QSize(2048, 1024));
        QCOMPARE(out.pixelColor(123, 99), QColor(Qt::green));
        QVERIFY(!references::readImage(dir.filePath("missing.png"), &out).isEmpty());
    }
    void adjacentCuts()
    {
        QTemporaryDir dir;
        Document doc;
        setup(doc);
        io::Episode ep;
        const QString path = dir.filePath("show.wpep");
        for (const auto &name : QStringList { "before", "middle", "after" }) {
            io::EpisodeCut cut;
            cut.file = dir.filePath(name + ".wpro");
            cut.cutNumber = name;
            QVERIFY(io::saveScene(doc.scene(), cut.file));
            ep.cuts.append(cut);
        }
        doc.setFilePath(ep.cuts[1].file);
        QVERIFY(io::saveEpisode(ep, path));
        QVERIFY(references::loadNeighbours(doc, path).isEmpty());
        QVERIFY(doc.onionSkin().enabled);
        QCOMPARE(doc.onionSkin().previousCut.pixelColor(40, 30), QColor(Qt::blue));
        QCOMPARE(doc.onionSkin().nextCut.pixelColor(40, 30), QColor(Qt::red));
        QCOMPARE(overlay(doc).pixelColor(40, 30).blue(), 255);
        doc.setCurrentFrame(3);
        QCOMPARE(overlay(doc).pixelColor(40, 30).alpha(), 0);
        doc.setCurrentFrame(5);
        QCOMPARE(overlay(doc).pixelColor(40, 30).red(), 255);
        ep.cuts.last().file = dir.filePath("missing.wpro");
        QVERIFY(io::saveEpisode(ep, path));
        QVERIFY(!references::loadNeighbours(doc, path).isEmpty());
        QVERIFY(!doc.onionSkin().previousCut.isNull());
        doc.resetScene(Scene::createDefault());
        QVERIFY(doc.onionSkin().previousCut.isNull());
        QVERIFY(doc.onionSkin().nextCut.isNull());
    }
    void registeredOnions()
    {
        Document doc;
        auto *l = setup(doc);
        l->transform.channel(Channel::PosX).setKey(0, 0);
        l->transform.channel(Channel::PosX).setKey(2, 20);
        OnionSkinSettings o;
        o.enabled = true;
        o.mode = OnionSkinSettings::Mode::Original;
        o.previous = 0;
        o.next = 1;
        auto render = [&] {
            QImage img(80, 60, QImage::Format_ARGB32_Premultiplied);
            img.fill(Qt::transparent);
            QPainter p(&img);
            p.translate(40, 30);
            Renderer::drawOnionSkins(p, doc.scene(), *l, 0, o);
            p.end();
            return img;
        };
        QVERIFY(render().pixelColor(60, 30).alpha() > 0);
        QCOMPARE(render().pixelColor(40, 30).alpha(), 0);
        o.registered = true;
        QVERIFY(render().pixelColor(40, 30).alpha() > 0);
        QCOMPARE(render().pixelColor(60, 30).alpha(), 0);
    }
    void playback()
    {
        Document doc;
        auto *l = setup(doc);
        const auto original = l->exposure;
        auto sequence = [&](CelPlayback p) {
            QVector<int> result;
            for (int i = 0; i < 6; ++i)
                result.append(p.sourceFrame(i, 6));
            return result;
        };
        QCOMPARE(sequence({ Mode::Offset, -1 }), QVector<int>({ 5, 0, 1, 2, 3, 4 }));
        QCOMPARE(sequence({ Mode::Fixed, 3 }), QVector<int>({ 3, 3, 3, 3, 3, 3 }));
        QCOMPARE(sequence({ Mode::PingPong, 0, 0, 2 }), QVector<int>({ 0, 1, 2, 1, 0, 1 }));
        QCOMPARE(sequence({ Mode::Reverse }), QVector<int>({ 5, 4, 3, 2, 1, 0 }));
        QCOMPARE(sequence({ Mode::PingPong, 10, 3, 3 }), QVector<int>({ 3, 3, 3, 3, 3, 3 }));
        doc.modifyLayer(
            l->uid, "Reverse", [](Layer &layer) { layer.playback.mode = Mode::Reverse; });
        QCOMPARE(l->exposure, original);
        QVERIFY(!doc.canEditCurrentLayer());
        auto rendered = [&](int frame) {
            return Renderer::renderFrame(doc.scene(), frame, 1, true).pixelColor(40, 30);
        };
        QCOMPARE(rendered(0), QColor(Qt::blue));
        QCOMPARE(rendered(2).alpha(), 0);
        QCOMPARE(rendered(5), QColor(Qt::red));
        l->effects.append(LayerEffect::create(LayerEffect::Type::InvertColours));
        QCOMPARE(rendered(0), QColor(Qt::yellow));
        l->effects.clear();
        auto scene = io::sceneFromJson(io::sceneToJson(doc.scene()));
        QVERIFY(scene && scene->findLayer(l->uid));
        QCOMPARE(scene->findLayer(l->uid)->playback.mode, Mode::Reverse);
        doc.undoStack()->undo();
        QCOMPARE(rendered(0), QColor(Qt::red));
        QVERIFY(doc.canEditCurrentLayer());
        QCOMPARE(l->exposure, original);
    }
    void playbackDialog()
    {
        Document doc;
        auto *l = setup(doc);
        AppContext c;
        c.doc = &doc;
        for (const auto &cmd : CommandRegistry::commands()) {
            if (cmd.id != "layer.celPlayback")
                continue;
            QVERIFY(cmd.enabled(c));
            QTimer::singleShot(0, [] {
                auto *d = qobject_cast<QDialog *>(QApplication::activeModalWidget());
                QVERIFY(d);
                auto *m = d->findChild<QComboBox *>();
                QVERIFY(m);
                m->setCurrentIndex(int(Mode::Reverse));
                d->accept();
            });
            cmd.run(c);
            QCOMPARE(l->playback.mode, Mode::Reverse);
            return;
        }
        QFAIL("Missing Cel Playback command");
    }
};
QTEST_MAIN(TestCelReferences)
#include "tst_cel_references.moc"
