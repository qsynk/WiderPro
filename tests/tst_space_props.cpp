// Scenery made by the program, and objects of one's own.

#include "agent/Mcp.h"
#include "app/space/SpaceDoc.h"
#include "app/space/SpaceFromDrawing.h"
#include "app/space/SpaceInsert.h"
#include "app/space/SpaceProps.h"
#include "comic/Panels.h"
#include "core/Document.h"
#include "core/Scene.h"
#include "render/Space3D.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QUndoStack>
#include <QtTest>

using namespace wp;

namespace {

    QJsonArray objectsOf(Document &doc)
    {
        return space::objects(*doc.layer(space::activeLayer(doc))->generator.space);
    }

    space::Vec size(const QJsonValue &object)
    {
        const QJsonArray box = object.toObject().value("box").toArray();
        const space::Vec a = space::vecOf(box.at(0)), b = space::vecOf(box.at(1));
        return { b[0] - a[0], b[1] - a[1], b[2] - a[2] };
    }

} // namespace

class TestSpaceProps : public QObject {
    Q_OBJECT

private slots:
    void eachPropIsOneObjectOfItsSizeStandingOnTheGround()
    {
        const QMap<QString, double> heights { { "room", 2.7 }, { "window", 1.1 }, { "door", 2.2 }, { "desk", 0.76 },
            { "chair", 0.92 }, { "staircase", 2.9 }, { "street", 6 }, { "tree", 3.2 }, { "fence", 0.99 } };
        for (auto it = heights.cbegin(); it != heights.cend(); ++it) {
            Document doc;
            const int steps = doc.undoStack()->count();
            QString error;
            QVERIFY2(space::insertProp(doc, it.key(), &error), qPrintable(it.key() + error));
            QCOMPARE(doc.undoStack()->count(), steps + 1);
            const QJsonArray all = objectsOf(doc);
            QCOMPARE(all.size(), 1);
            const space::Vec s = size(all.first());
            QVERIFY2(std::abs(s[1] - it.value()) < it.value() * 0.25, qPrintable(it.key() + QString::number(s[1])));
        }
    }

    void aSecondThingStandsBesideTheFirst()
    {
        Document doc;
        space::insertProp(doc, "desk");
        space::insertProp(doc, "chair");
        const QJsonArray all = objectsOf(doc);
        QCOMPARE(all.size(), 2);
        const double deskRight = space::vecOf(all.at(0).toObject().value("box").toArray().at(1))[0];
        const double chairLeft = space::vecOf(all.at(1).toObject().value("box").toArray().at(0))[0];
        QVERIFY(chairLeft > deskRight);
    }

    // A street that comes in round a figure: the figure stands on it and is
    // not hidden by a house, also after framing everything.
    void sceneryLeavesTheFigureInSight()
    {
        for (const char *prop : { "street", "room" }) {
            Document doc;
            const int figure = space::insertShape(doc, "mannequin");
            QVERIFY(space::insertProp(doc, prop));
            const Uid layer = space::activeLayer(doc);
            const QSize frame(doc.scene().width, doc.scene().height);
            const auto seen = [&] {
                const auto now = space::posed(*doc.layer(layer), 0);
                const WpSpaceView view = space::frameView(frame);
                const double chest[3] = { 0, 1.2, 0 };
                double on[3];
                if (!wp_space_project(now->handle(), &view, "", chest, on))
                    return false;
                WpHit hit {};
                WpError error {};
                return wp_space_pick(now->handle(), &view, "", on[0], on[1], &hit, &error)
                    && int(hit.object) == figure;
            };
            QVERIFY2(seen(), prop);
            QVERIFY(space::edit(doc, layer,
                space::framingScript(*space::posed(*doc.layer(layer), 0), frame, 0, nullptr, nullptr), "f"));
            QVERIFY2(seen(), prop);
        }
    }

    // In a comic panel a new figure stands inside the panel; another panel gets
    // a 3D layer of its own.
    void aNewThingStandsInThePanelOneWorksIn()
    {
        Document doc;
        const double w = doc.scene().width, h = doc.scene().height;
        const QRectF left(-w * 0.45, -h * 0.4, w * 0.35, h * 0.5),
            right(w * 0.05, -h * 0.1, w * 0.4, h * 0.55); // The stage's middle is 0,0
        const Uid first = comic::addPanel(doc, comic::Frame::rect(left));
        const Uid second = comic::addPanel(doc, comic::Frame::rect(right));
        for (const auto &[panel, box] : { std::pair(first, left), std::pair(second, right) }) {
            doc.setCurrentLayer(comic::drawingLayerOf(doc, panel));
            const int figure = space::insertShape(doc, "mannequin");
            QVERIFY(figure);
            const Uid layer = space::activeLayer(doc);
            const Layer *folder = doc.layer(panel);
            bool inside = false;
            for (const Layer *l = doc.layer(layer); l; l = l->parent)
                inside = inside || l == folder;
            QVERIFY(inside);
            const auto now = space::posed(*doc.layer(layer), 0);
            const WpSpaceView view = space::frameView({ int(w), int(h) });
            const QTransform stage = space::pictureToStage(doc, *doc.layer(layer), 0);
            for (const QJsonValue &v : space::bones(*now, figure)) {
                const space::Vec head = space::vecOf(v.toObject().value("head"));
                double on[3];
                QVERIFY(wp_space_project(now->handle(), &view, "", head.data(), on));
                const QPointF at = stage.map(QPointF(on[0], on[1]));
                QVERIFY2(box.adjusted(-2, -2, 2, 2).contains(at),
                    qPrintable(QStringLiteral("%1 %2").arg(at.x()).arg(at.y())));
            }
        }
    }

    // A closed shape drawn on a layer becomes a solid where it was drawn, on
    // the floor, in the colour it was filled with; the drawing is hidden.
    void aDrawingBecomesASolidWhereItWas()
    {
        for (const bool round : { false, true }) {
            Document doc;
            const Uid drawing = doc.currentLayerUid();
            const double w = doc.scene().width, h = doc.scene().height;
            agent::McpSession session(AppContext { &doc });
            const QJsonObject drawn = session.call("wp_do",
                { { "script", QStringLiteral("col #c04030\nR %1 %2 %3 %4")
                                      .arg(300 * 1000 / w).arg(200 * 1000 / h).arg(300 * 1000 / w).arg(500 * 1000 / h) } });
            QVERIFY2(!drawn.value("isError").toBool(), "draw");
            QString error;
            const int made = round ? space::turnDrawing(doc, &error) : space::pullDrawing(doc, 0, &error);
            QVERIFY2(made, qPrintable(error));
            QVERIFY(!doc.layer(drawing)->visible);
            const Uid layer = space::activeLayer(doc);
            const auto scene = space::posed(*doc.layer(layer), 0);
            const QJsonArray box = space::object(*scene, made).value("box").toArray();
            QVERIFY(std::abs(space::vecOf(box.at(0))[1]) < 0.02);
            const WpSpaceView view = space::frameView({ int(w), int(h) });
            const auto picks = [&](double x, double y) {
                WpHit hit {};
                WpError why {};
                return wp_space_pick(scene->handle(), &view, "", x, y, &hit, &why) && int(hit.object) == made;
            };
            QVERIFY(picks(450, 450));
            QVERIFY(picks(330, 230));
            QVERIFY(!picks(250, 450));
            QVERIFY(!picks(450, 760));
            doc.undoStack()->undo();
            QVERIFY(doc.layer(drawing)->visible);
            QVERIFY(!space::activeLayer(doc));
        }
    }

    // What is painted over a model goes onto its texture, stays when the view
    // turns, and comes back with undo.
    void paintingOverAModelGoesOntoIt()
    {
        Document doc;
        const double w = doc.scene().width, h = doc.scene().height;
        const Uid drawing = doc.currentLayerUid();
        const int cube = space::insertShape(doc, "cube");
        QVERIFY(cube);
        const Uid layer = space::activeLayer(doc);
        doc.setCurrentLayer(drawing);
        agent::McpSession session(AppContext { &doc });
        const auto run = [&](const QString &script) {
            const QJsonObject out = session.call("wp_do", { { "script", script } });
            return !out.value("isError").toBool();
        };
        QVERIFY(run(QStringLiteral("col #ff0000\nR 400 400 200 200")));
        const int steps = doc.undoStack()->index();
        QString error;
        QVERIFY2(space::paintDrawing(doc, &error), qPrintable(error));
        QCOMPARE(doc.undoStack()->index(), steps + 1);
        const auto red = [&](const QImage &img, int x, int y) {
            const QColor c = img.pixelColor(x, y);
            return c.red() > 120 && c.green() < 60 && c.blue() < 90;
        };
        const auto shot = [&] {
            return renderSpace3D(*space::posed(*doc.layer(layer), 0), space::frameView({ int(w), int(h) }));
        };
        QVERIFY(red(shot(), int(w / 2), int(h / 2)));
        // Saved with the scene.
        const auto back = Scene3D::load(doc.layer(layer)->generator.space->save());
        QVERIFY(back);
        QVERIFY(red(renderSpace3D(*back, space::frameView({ int(w), int(h) })), int(w / 2), int(h / 2)));
        doc.undoStack()->undo();
        QVERIFY(!red(shot(), int(w / 2), int(h / 2)));
        // Nothing drawn: a message and no step.
        doc.undoStack()->redo();
        QVERIFY(!space::paintDrawing(doc, &error));
        QVERIFY(!error.isEmpty());
    }

    // What takes longer is done beside the window: a cancel leaves the project
    // and the disk as they were, and an export arrives whole.
    void longWorkCanBeCancelled()
    {
        Document doc;
        const Uid drawing = doc.currentLayerUid();
        QVERIFY(space::insertShape(doc, "cube"));
        doc.setCurrentLayer(drawing);
        const AppContext ctx { &doc };
        agent::McpSession session(ctx);
        session.call("wp_do", { { "script", "col #ff0000\nR 400 400 200 200" } });
        const int steps = doc.undoStack()->index();
        bool done = false;
        QString why;
        int painted = -1;
        space::Cancel stop = space::paintDrawingLater(ctx, [&](int n, const QString &w) { done = true, painted = n, why = w; });
        QVERIFY(stop);
        *stop = true;
        QTRY_VERIFY(done);
        QCOMPARE(painted, 0);
        QVERIFY(!why.isEmpty());
        QCOMPARE(doc.undoStack()->index(), steps);

        QTemporaryDir folder;
        const QString path = folder.filePath("scene.obj");
        done = false;
        stop = space::exportModelLater(ctx, path, {}, [&](const QString &w) { done = true, why = w; });
        *stop = true;
        QTRY_VERIFY(done);
        QVERIFY(!QFile::exists(path));
        done = false;
        space::exportModelLater(ctx, path, {}, [&](const QString &w) { done = true, why = w; });
        QTRY_VERIFY(done);
        QVERIFY2(why.isEmpty(), qPrintable(why));
        QVERIFY(QFile::exists(path));
        QVERIFY(QFile::exists(folder.filePath("scene.mtl")));
        QCOMPARE(QDir(folder.path()).entryList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden).size(), 0);

        // The same through one line of a connected app.
        const QJsonObject said = session.call("wp_do", { { "script", "3d paint" } });
        QVERIFY(!said.value("isError").toBool());
        QVERIFY(said.value("content").toArray().at(0).toObject().value("text").toString().contains("1 painted"));
        const QJsonObject drawn = session.call("wp_do", { { "script", "3d draw" } });
        QVERIFY(!drawn.value("isError").toBool());
        QVERIFY(!space::activeLayer(doc));
    }

    void onesOwnObjectIsKeptForEveryProject()
    {
        QTemporaryDir folder;
        space::setPropFolder(folder.path());
        space::Vec was {};
        {
            Document doc;
            const int id = space::insertProp(doc, "chair");
            QString error;
            QVERIFY2(space::saveObject(doc, id, "My chair.", &error), qPrintable(error));
            was = size(objectsOf(doc).first());
        }
        QVERIFY(space::props().last().own);
        Document doc;
        QString error;
        QVERIFY2(space::insertProp(doc, space::props().last().id, &error), qPrintable(error));
        const space::Vec now = size(objectsOf(doc).first());
        for (int i = 0; i < 3; ++i)
            QVERIFY(std::abs(now[i] - was[i]) < 1e-3);
        QVERIFY(space::removeObject(space::props().last().id));
        QVERIFY(!space::props().last().own);
        space::setPropFolder({});
    }
};

QTEST_MAIN(TestSpaceProps)
#include "tst_space_props.moc"
