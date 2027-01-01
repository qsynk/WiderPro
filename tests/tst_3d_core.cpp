// A 3D layer: it is seen on the canvas and in exports, moves with its layer
// and with keys, its changes are undone, and it comes back from a file.

#include "core/Document.h"
#include "core/Scene3D.h"
#include "io/ProjectContainer.h"
#include "io/ProjectIO.h"
#include "render/Renderer.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QtTest>

using namespace wp;

namespace {

// A project of 320 x 180 with one 3D layer: a red cube in the middle.
struct Stage {
    Document doc;
    Uid layer = 0;

    Stage()
    {
        doc.scene().width = 320;
        doc.scene().height = 180;
        Layer *l = doc.addLayer(LayerType::Generator, QStringLiteral("3D"));
        layer = l->uid;
        doc.modifyLayer(layer, QStringLiteral("3D"), [](Layer &x) {
            x.generator = GeneratorSettings::create(GeneratorSettings::Type::Space3D);
        });
        edit(QStringLiteral("obj - Cube\nobj + cube color=#ff0000 name=Box\n"
                            "cam eye=0,0,5 target=0,0,0 lens=48\nline on=0\nenv shadow=0"));
    }
    bool edit(const QString &script)
    {
        QString error;
        const bool ok = editScene3D(doc, layer, script, QStringLiteral("edit"), &error);
        if (!ok)
            qWarning() << error;
        return ok;
    }
    const Layer &l() { return *doc.scene().findLayer(layer); }
};

QImage shot(const Scene &scene, int frame = 0, double scale = 1.0)
{
    return Renderer::renderFrame(scene, frame, scale);
}

// The middle and width of the red pixels.
QRect red(const QImage &img)
{
    QRect out;
    for (int y = 0; y < img.height(); ++y)
        for (int x = 0; x < img.width(); ++x) {
            const QColor c = img.pixelColor(x, y);
            if (c.red() > 100 && c.green() < 60 && c.blue() < 90)
                out |= QRect(x, y, 1, 1);
        }
    return out;
}

} // namespace

class Test3DCore : public QObject {
    Q_OBJECT
private slots:
    void aCubeIsSeen()
    {
        Stage s;
        const QRect box = red(shot(s.doc.scene()));
        QVERIFY2(box.width() > 20, "the cube is not there");
        QVERIFY(qAbs(box.center().x() - 160) <= 2 && qAbs(box.center().y() - 90) <= 2);
        // At twice the size it is drawn with twice the pixels.
        const QRect big = red(shot(s.doc.scene(), 0, 2.0));
        QVERIFY(qAbs(big.width() - 2 * box.width()) <= 3);
    }

    void theLayerMovesAndSizesIt()
    {
        Stage s;
        const QRect before = red(shot(s.doc.scene()));
        s.doc.modifyLayer(s.layer, QStringLiteral("move"), [](Layer &x) {
            x.transform.channel(Channel::PosX).setBaseValue(60);
            x.transform.channel(Channel::ScaleX).setBaseValue(0.5);
            x.transform.channel(Channel::ScaleY).setBaseValue(0.5);
        });
        const QRect after = red(shot(s.doc.scene()));
        QVERIFY(qAbs(after.center().x() - before.center().x() - 60) <= 2);
        QVERIFY(qAbs(after.width() - before.width() / 2) <= 2);
    }

    void changesAreUndoneAndRefusedOnesChangeNothing()
    {
        Stage s;
        const auto first = s.l().generator.space;
        const QImage before = shot(s.doc.scene());
        QVERIFY(s.edit(QStringLiteral("xf Box pos=1,0,0")));
        QVERIFY(shot(s.doc.scene()) != before);
        s.doc.undoStack()->undo();
        QCOMPARE(s.l().generator.space.get(), first.get());
        QCOMPARE(shot(s.doc.scene()), before);
        QString error;
        QVERIFY(!editScene3D(s.doc, s.layer, QStringLiteral("obj + nothing"), {}, &error));
        QVERIFY(error.contains(QStringLiteral("nothing")));
        QCOMPARE(s.l().generator.space.get(), first.get());
    }

    void keysMoveThingsInTime()
    {
        Stage s;
        s.doc.modifyLayer(s.layer, QStringLiteral("key"), [](Layer &x) {
            AnimatedValue v;
            v.setKey(0, -1.0);
            v.setKey(10, 1.0);
            x.generator.tracks.insert(QStringLiteral("obj/Box/pos/x"), v);
        });
        const QRect start = red(shot(s.doc.scene(), 0)), end = red(shot(s.doc.scene(), 10));
        QVERIFY2(end.center().x() > start.center().x() + 40, "the key does not move the cube");
    }

    void textBecomesAModel()
    {
        auto space = Scene3D::create();
        QString error;
        QVERIFY2(space->addText(QStringLiteral("Ao"), QFont(), 1.0, 0.2, 0.01, &error),
            qPrintable(error));
        const auto objects = space->query(QStringLiteral("outline"))
                                 .value(QStringLiteral("objects"))
                                 .toArray();
        QVERIFY(objects.size() >= 2);
        for (const auto &o : objects)
            QVERIFY(o.toObject().value(QStringLiteral("triangles")).toInt() > 8);
    }

    void picturesGoInAndOut()
    {
        auto space = Scene3D::create();
        QImage img(4, 2, QImage::Format_ARGB32_Premultiplied);
        img.fill(Qt::green);
        const int id = space->setPicture(0, img);
        QVERIFY(id > 0);
        QCOMPARE(space->picture(id), img);
    }

    void theProjectKeepsIt()
    {
        Stage s;
        s.doc.modifyLayer(s.layer, QStringLiteral("key"), [](Layer &x) {
            AnimatedValue v;
            v.setKey(3, 0.5);
            x.generator.tracks.insert(QStringLiteral("obj/Box/rot/y"), v);
        });
        const quint64 hash = s.l().generator.space->hash();
        const QImage picture = shot(s.doc.scene(), 3);
        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("p.wpro"));
        io::SaveCache cache;
        io::SaveStats stats;
        QString error;
        QVERIFY2(io::saveProject(s.doc.scene(), path, { &cache, false, &stats }, &error),
            qPrintable(error));
        QStringList missing;
        io::SaveCache loadedCache;
        const auto back = io::loadProject(path, &loadedCache, &missing, &error);
        QVERIFY2(back, qPrintable(error));
        QVERIFY(missing.isEmpty());
        const Layer *l = back->findLayer(s.layer);
        QVERIFY(l && l->generator.space);
        QCOMPARE(l->generator.space->hash(), hash);
        QVERIFY(l->generator.tracks.contains(QStringLiteral("obj/Box/rot/y")));
        QCOMPARE(shot(*back, 3), picture);

        // A change of place writes the settings again, not the mesh.
        QVERIFY(s.edit(QStringLiteral("xf Box pos=0.5,0,0")));
        io::SaveStats again;
        QVERIFY(io::saveProject(s.doc.scene(), path, { &cache, false, &again }, &error));
        QVERIFY2(again.copied >= 1, "the unchanged mesh was written again");
        const auto moved = io::loadProject(path, nullptr, &missing, &error);
        QVERIFY(moved);
        QCOMPARE(moved->findLayer(s.layer)->generator.space->hash(),
            s.l().generator.space->hash());
    }

    void theLayerAloneKeepsIt()
    {
        // Templates, the clipboard and recordings carry a layer as JSON.
        Stage s;
        const QJsonObject json = io::layerToJson(s.l());
        const auto back = io::layerFromJson(json);
        QVERIFY(back && back->generator.space);
        QCOMPARE(back->generator.type, GeneratorSettings::Type::Space3D);
        QCOMPARE(back->generator.space->hash(), s.l().generator.space->hash());
    }
};

QTEST_MAIN(Test3DCore)
#include "tst_3d_core.moc"
