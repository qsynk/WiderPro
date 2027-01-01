#include "app/MainWindow.h"
#include "core/CanvasSize.h"
#include "io/FileObjects.h"
#include "io/ProjectIO.h"
#include "io/package/Package.h"
#include "io/psd/PsdFile.h"

#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QUndoStack>

using namespace wp;

class ProjectWorkflow : public QObject {
    Q_OBJECT
    static BitmapCanvas bitmap(QColor color)
    {
        QImage image(12, 8, QImage::Format_ARGB32_Premultiplied);
        image.fill(color);
        return { image, { -6, -4 }, 1 };
    }

private slots:
    void initTestCase() { QStandardPaths::setTestModeEnabled(true); }

    void timelines()
    {
        Document doc;
        auto *original = doc.currentLayer();
        const auto first = doc.scene().timelineName;
        const auto name = doc.createDrawing(original->uid, 0);
        doc.setCurrentFrame(4);
        QVERIFY(doc.addTimeline(" B ", true));
        QVERIFY(doc.currentLayer() != original);
        QCOMPARE(doc.scene().timelineName, "B");
        QVERIFY(!doc.addTimeline(first, false));
        QVERIFY(!doc.renameTimeline("   "));
        auto *second = doc.currentLayer();
        QVERIFY(second->findDrawing(name));
        doc.renameDrawing(second->uid, name, "key");
        QVERIFY(original->findDrawing(name));
        QVERIFY(doc.renameTimeline("C"));
        QVERIFY(doc.switchTimeline(first));
        QCOMPARE(doc.currentLayer(), original);
        QVERIFY(!doc.removeTimeline(first));
        QVERIFY(doc.removeTimeline("C"));
        QVERIFY(doc.scene().otherTimelines.empty());
        doc.undoStack()->undo();
        doc.undoStack()->undo();
        QCOMPARE(doc.currentLayer(), second);
        QCOMPARE(doc.scene().timelineName, "C");
        doc.undoStack()->undo();
        doc.undoStack()->undo();
        QVERIFY(second->findDrawing(name));
        doc.undoStack()->undo();
        QCOMPARE(doc.currentLayer(), original);
        QCOMPARE(doc.currentFrame(), 4);
        QVERIFY(doc.scene().otherTimelines.empty());
        doc.undoStack()->undo();
        QVERIFY(!original->findDrawing(name));
        while (doc.undoStack()->canRedo())
            doc.undoStack()->redo();
        QCOMPARE(doc.currentLayer(), original);
        QVERIFY(doc.scene().otherTimelines.empty());
        QVERIFY(doc.addTimeline("Blank", false));
        QVERIFY(!doc.currentLayer()->findDrawing(name));
        QVERIFY(doc.scene().otherTimelines.at(first)->drawingLayers().front()->findDrawing(name));
    }

    void linkedArtworkAndTimelines()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QDir root(dir.path());
        QVERIFY(root.mkdir("before"));
        const auto path = root.filePath("before/source.png");
        QVERIFY(bitmap(Qt::red).image.save(path));
        Document doc;
        QString error;
        auto *layer
            = io::insertFileObject(doc, path, io::readFileObject(path, { 320, 240 }, &error));
        QVERIFY2(layer, qPrintable(error));
        const auto uid = layer->uid;
        QCOMPARE(layer->exposure.last(), layer->fileDrawing);
        doc.renameDrawing(uid, layer->fileDrawing, "bg");
        QCOMPARE(layer->fileDrawing, "bg");
        layer->locked = true;
        QVERIFY(!io::replaceFileObject(doc, uid, path, bitmap(Qt::blue)));
        layer->locked = false;
        const auto relink = root.filePath("new.png");
        QVERIFY(io::replaceFileObject(doc, uid, relink, bitmap(Qt::blue)));
        QCOMPARE(layer->fileSource, relink);
        QCOMPARE(layer->findDrawing("bg")->layer(ArtLayer::Colour).bitmap.image.pixelColor(1, 1),
            QColor(Qt::blue));
        doc.undoStack()->undo();
        QCOMPARE(layer->fileSource, path);
        QVERIFY(doc.addTimeline("Preview", true));
        const auto project = root.filePath("before/test.wpro");
        QVERIFY2(io::saveScene(doc.scene(), project, &error), qPrintable(error));
        QVERIFY(root.rename("before", "after"));
        auto scene = io::loadScene(root.filePath("after/test.wpro"), &error);
        QVERIFY2(scene, qPrintable(error));
        QCOMPARE(scene->timelineName, "Preview");
        QCOMPARE(scene->otherTimelines.size(), size_t(1));
        QVERIFY(io::missingFileObjects(*scene).isEmpty());
        const auto moved = root.filePath("after/source.png");
        QVERIFY(QFile::remove(moved));
        scene = io::loadScene(root.filePath("after/test.wpro"), &error);
        QVERIFY2(scene, qPrintable(error));
        QCOMPARE(io::missingFileObjects(*scene), QStringList { moved });
        auto package = io::packageFromBytes(io::packageToBytes(*scene, &error), &error);
        QVERIFY2(package, qPrintable(error));
        auto *saved = package->otherTimelines.at("Timeline 1")->findLayer(uid);
        QVERIFY(saved);
        QCOMPARE(saved->fileDrawing, "bg");
        const auto *drawing = saved->findDrawing("bg");
        QVERIFY(drawing);
        QCOMPARE(drawing->layer(ArtLayer::Colour).bitmap.image.pixelColor(1, 1), QColor(Qt::red));
    }

    void networkLinksAreNotContacted()
    {
        QTemporaryDir dir;
        const auto missing = dir.filePath("gone.png");
        const QStringList sources { "//untrusted-host/share/a.png",
            "\\\\untrusted-host\\share\\b.png", missing };
        const auto result = io::checkLinkedFiles(sources, dir.filePath("scene.wpro"));
        QCOMPARE(result.unchecked, sources.mid(0, 2));
        QCOMPARE(result.missing, QStringList { missing });
    }

    void reloadAfterResample()
    {
        Document doc;
        auto *l = io::insertFileObject(doc, "test.png", bitmap(Qt::red));
        QVERIFY(l);
        QVERIFY(canvasSize::resample(doc, doc.scene().width * 2).isEmpty());
        QVERIFY(io::replaceFileObject(doc, l->uid, l->fileSource, bitmap(Qt::green)));
        QCOMPARE(l->findDrawing(l->fileDrawing)->layer(ArtLayer::Colour).bitmap.bounds(),
            QRectF(-12, -8, 24, 16));
        doc.deleteDrawing(l->uid, l->fileDrawing);
        QVERIFY(l->fileSource.isEmpty());
        doc.undoStack()->undo();
        QVERIFY(!l->fileSource.isEmpty());
        QVERIFY(l->findDrawing(l->fileDrawing));
    }

    void photoshopLink()
    {
        QTemporaryDir dir;
        io::psd::PsdDocument source;
        source.width = 12;
        source.height = 8;
        source.merged = bitmap(Qt::yellow).image.convertToFormat(QImage::Format_RGBA64);
        QString error;
        const auto path = dir.filePath("target.psd");
        QVERIFY2(io::psd::writePsdFile(source, path, &error), qPrintable(error));
        const auto result = io::readFileObject(path, { 320, 240 }, &error);
        QVERIFY2(!result.isNull(), qPrintable(error));
        QCOMPARE(result.image.pixelColor(2, 1), QColor(Qt::yellow));
        QCOMPARE(result.bounds().center(), QPointF());
    }

    void checksumAndLegacy()
    {
        QTemporaryDir dir;
        Document doc;
        const auto path = dir.filePath("test.wpro");
        QString error;
        QVERIFY(io::saveSceneText(doc.scene(), path, &error)); // An older file
        QFile f(path);
        QVERIFY(f.open(QIODevice::ReadOnly));
        auto json = QJsonDocument::fromJson(f.readAll()).object();
        f.close();
        QCOMPARE(json.value("sha256").toString().size(), 64);
        auto scene = json.value("scene").toObject();
        scene["width"] = 777;
        json["scene"] = scene;
        auto write = [&] {
            QVERIFY(f.open(QIODevice::WriteOnly));
            QVERIFY(f.write(QJsonDocument(json).toJson()) > 0);
            f.close();
        };
        write();
        QVERIFY(!io::loadScene(path, &error));
        QVERIFY(error.contains("integrity"));
        json.remove("sha256");
        write();
        auto legacy = io::loadScene(path, &error);
        QVERIFY2(legacy, qPrintable(error));
        QCOMPARE(legacy->width, 777);
        doc.scene().colourModel.image = QImage(32768, 1, QImage::Format_ARGB32_Premultiplied);
        QVERIFY(!io::saveScene(doc.scene(), path, &error));
        auto intact = io::loadScene(path, &error);
        QVERIFY(intact);
        QCOMPARE(intact->width, 777);
        // The same for a filter mask that cannot be encoded.
        doc.scene().colourModel.image = { };
        LayerEffect effect;
        effect.mask.emplace();
        effect.mask->art.bitmap.image = QImage(32768, 1, QImage::Format_ARGB32_Premultiplied);
        effect.mask->art.bitmap.image.fill(Qt::white);
        doc.currentLayer()->effects.append(effect);
        QVERIFY(!io::saveScene(doc.scene(), path, &error));
    }

    void resizeAndCrop()
    {
        Document doc;
        doc.setSceneSettings(100, 80, 24, 12, Qt::white);
        auto *l = doc.currentLayer();
        auto &x = l->transform.channel(Channel::PosX);
        x.setKey(0, 3);
        x.setKey(5, 7);
        l->mask.emplace();
        l->mask->linked = false;
        l->mask->art.bitmap = bitmap(Qt::black);
        SelectionMask sel;
        sel.alpha = QImage(30, 20, QImage::Format_Alpha8);
        sel.alpha.fill(255);
        sel.origin = { 5, -5 };
        doc.setSelection(sel, "Select");
        QVERIFY(canvasSize::resize(doc, { 160, 120 }, { 0, 0 }).isEmpty());
        QCOMPARE(l->transform.channel(Channel::PosX).valueAt(5), -23.);
        QCOMPARE(l->mask->art.bitmap.origin, QPointF(-36, -24));
        QCOMPARE(doc.selection().origin, QPointF(-25, -25));
        doc.undoStack()->undo();
        QCOMPARE(doc.scene().width, 100);
        QCOMPARE(doc.selection().origin, sel.origin);
        QVERIFY(canvasSize::crop(doc).isEmpty());
        QCOMPARE(doc.scene().width, 30);
        QCOMPARE(doc.scene().height, 20);
        QCOMPARE(doc.selection().bounds().center(), QPointF());
        QCOMPARE(l->transform.channel(Channel::PosX).valueAt(5), -13.);
        doc.undoStack()->undo();
        QCOMPARE(l->transform.channel(Channel::PosX).valueAt(5), 7.);
        QVERIFY(!canvasSize::resize(doc, { 1, 20 }, { }).isEmpty());
    }

    void resample()
    {
        Document doc;
        doc.setSceneSettings(100, 80, 24, 12, Qt::white);
        auto *l = doc.currentLayer();
        const auto name = doc.createDrawing(l->uid, 0);
        auto &d = l->drawings.at(name);
        d.pivot = { 3, -2 };
        d.subArt[7].bitmap = bitmap(Qt::red);
        auto &stroke = d.layer(ArtLayer::Line).strokes.emplaceBack();
        stroke.points.push_back({ { 2, 3 } });
        stroke.width = 3;
        l->drawings["unused"] = d;
        l->drawings["unused"].name = "unused";
        const auto timing = l->exposure;
        l->locked = true;
        doc.scene().camera.channel(Channel::PosY).setKey(5, 7);
        const auto index = doc.undoStack()->index();
        int last = 0;
        QVERIFY(canvasSize::resample(doc, 200, [&](int done, int total) {
            last = done;
            return done < total;
        }).isEmpty());
        QVERIFY(last > 0);
        QCOMPARE(doc.undoStack()->index(), index);
        QCOMPARE(doc.scene().width, 100);
        QCOMPARE(l->drawings.at(name).subArt.at(7).bitmap.image.size(), QSize(12, 8));
        QVERIFY(canvasSize::resample(doc, 200).isEmpty());
        QCOMPARE(doc.undoStack()->index(), index + 1);
        QCOMPARE(doc.scene().height, 160);
        QCOMPARE(doc.scene().camera.channel(Channel::PosY).valueAt(5), 14.);
        QCOMPARE(l->exposure, timing);
        QCOMPARE(l->drawings.at("unused").pivot, QPointF(6, -4));
        QCOMPARE(l->drawings.at(name).subArt.at(7).bitmap.image.size(), QSize(24, 16));
        const auto &result = l->drawings.at(name).layer(ArtLayer::Line).strokes.first();
        QCOMPARE(result.points.first().pos, QPointF(4, 6));
        QCOMPARE(result.width, 6.f);
        doc.undoStack()->undo();
        QCOMPARE(l->drawings.at(name).subArt.at(7).bitmap.image.size(), QSize(12, 8));
        QCOMPARE(doc.scene().height, 80);
        l->drawings.at("unused").subArt[7].bitmap.image
            = QImage(500, 500, QImage::Format_ARGB32_Premultiplied);
        QVERIFY(!canvasSize::resample(doc, 16384).isEmpty());
        QCOMPARE(doc.scene().width, 100);
        QCOMPARE(doc.undoStack()->index(), index);
    }

    void numberedSaves()
    {
        QTemporaryDir dir;
        MainWindow window;
        const auto path = dir.filePath("cut.wpro");
        QVERIFY(window.saveAsPath(path));
        QFile existing(dir.filePath("cut_001.wpro"));
        QVERIFY(existing.open(QIODevice::WriteOnly));
        existing.write("keep");
        existing.close();
        QVERIFY(window.document()->addTimeline("Alternate", false));
        QVERIFY(window.saveIncremental());
        QVERIFY(window.waitForSaves());
        QCOMPARE(window.document()->filePath(), dir.filePath("cut_002.wpro"));
        QVERIFY(existing.open(QIODevice::ReadOnly));
        QCOMPARE(existing.readAll(), QByteArray("keep"));
        auto previous = io::loadScene(path);
        QVERIFY(previous);
        QVERIFY(previous->otherTimelines.empty());
        auto scene = io::loadScene(window.document()->filePath());
        QVERIFY(scene);
        QCOMPARE(scene->timelineName, "Alternate");
        QCOMPARE(io::nextSavePath(dir.filePath("cut_999.wpro")), dir.filePath("cut_1000.wpro"));
    }
};

QTEST_MAIN(ProjectWorkflow)
#include "tst_project_workflow.moc"
