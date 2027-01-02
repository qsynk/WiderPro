// A 3D scene turned into a drawing, and perspective guides from its camera.

#include "app/space/SpaceDoc.h"
#include "app/space/SpaceDraw.h"
#include "app/space/SpaceInsert.h"
#include "core/Document.h"
#include "core/Scene.h"

#include <QUndoStack>
#include <QtTest>

using namespace wp;

namespace {

    const Layer *named(const Layer &folder, const QString &name)
    {
        for (const auto &c : folder.children)
            if (c->name == name)
                return c.get();
        return nullptr;
    }

    const BitmapCanvas &paint(const Layer &l)
    {
        return l.drawings.begin()->second.layer(ArtLayer::Line).bitmap;
    }

    int painted(const QImage &image)
    {
        int n = 0;
        for (int y = 0; y < image.height(); y += 2)
            for (int x = 0; x < image.width(); x += 2)
                n += qAlpha(image.pixel(x, y)) > 0;
        return n;
    }

} // namespace

class TestSpaceDraw : public QObject {
    Q_OBJECT

private slots:
    void theSceneBecomesLinesColoursAndShadeOnLayersOfTheirOwn()
    {
        Document doc;
        QVERIFY(space::insertShape(doc, "mannequin"));
        const Uid solid = doc.currentLayerUid();
        const int steps = doc.undoStack()->count();
        QString error;
        const Uid group = space::turnIntoDrawing(doc, solid, &error);
        QVERIFY2(group, qPrintable(error));
        QCOMPARE(doc.undoStack()->count(), steps + 1);
        const Layer *folder = doc.layer(group);
        const Layer *lines = named(*folder, "3D lines"), *colours = named(*folder, "3D colours"),
                    *shade = named(*folder, "3D shade");
        QVERIFY(lines && colours && shade);
        QCOMPARE(lines->indexInParent(), 0);
        QVERIFY(shade->blend == BlendMode::Multiply);
        QVERIFY(!doc.layer(solid)->visible);
        QCOMPARE(doc.currentLayerUid(), lines->uid);
        // The lines are strokes that can be edited, on the figure.
        const auto &strokes = lines->drawings.begin()->second.layer(ArtLayer::Line).strokes;
        QVERIFY(strokes.size() > 20);
        QRectF all;
        for (const VectorStroke &s : strokes)
            all = all.united(s.bounds());
        QVERIFY2(all.height() > 600 && all.height() < 1080 && std::abs(all.center().x()) < 200,
            qPrintable(QString::number(all.height())));
        QVERIFY(painted(paint(*colours).image) > painted(paint(*shade).image));
        QVERIFY(painted(paint(*shade).image) > 0);
        doc.undoStack()->undo();
        QVERIFY(!doc.layer(group));
        QVERIFY(doc.layer(solid)->visible);
    }

    void theShadowOnTheFloorIsKept()
    {
        Document doc;
        QVERIFY(space::insertShape(doc, "cube"));
        const Uid solid = doc.currentLayerUid();
        QVERIFY(space::edit(doc, solid, "env ground=1\nlt 2 az=90 el=30", "sun"));
        const Uid group = space::turnIntoDrawing(doc, solid);
        const Layer *shadow = named(*doc.layer(group), "3D shadow"), *colours = named(*doc.layer(group), "3D colours");
        QVERIFY(shadow && colours);
        // Beside the cube, on the floor, not only on the cube itself.
        const BitmapCanvas &dark = paint(*shadow), &body = paint(*colours);
        int beside = 0;
        for (int y = 0; y < dark.image.height(); y += 2)
            for (int x = 0; x < dark.image.width(); x += 2) {
                if (!qAlpha(dark.image.pixel(x, y)))
                    continue;
                const QPoint in = (QPointF(x, y) + dark.origin - body.origin).toPoint();
                beside += !body.image.rect().contains(in) || !qAlpha(body.image.pixel(in));
            }
        QVERIFY2(beside > 500, qPrintable(QString::number(beside)));
    }

    void guidesAgreeWithTheCamera()
    {
        Document doc;
        QVERIFY(space::insertShape(doc, "cube"));
        const Uid solid = doc.currentLayerUid();
        // Level, cornerwise: two points on a horizon in the middle.
        QVERIFY(space::edit(doc, solid, "cam eye=4,1,4 target=0,1,0", "look"));
        QVERIFY(space::perspectiveGuides(doc, solid));
        QCOMPARE(doc.scene().guides.size(), 1);
        Guide g = doc.scene().guides.first();
        QVERIFY(g.type == Guide::Type::Perspective2);
        QVERIFY(std::abs(g.horizonY) < 2);
        QVERIFY(g.vp1.x() < -900 && g.vp2.x() > 900);
        QVERIFY(std::abs(g.vp1.x() + g.vp2.x()) < 5);
        // From in front: one point, in the middle.
        QVERIFY(space::edit(doc, solid, "cam eye=0,1,6 target=0,1,0", "look"));
        QVERIFY(space::perspectiveGuides(doc, solid));
        QCOMPARE(doc.scene().guides.size(), 1);
        g = doc.scene().guides.first();
        QVERIFY(g.type == Guide::Type::Perspective1);
        QVERIFY(std::abs(g.vp1.x()) < 2 && std::abs(g.vp1.y()) < 2);
        // Looking down: a third point below, and the horizon high up.
        QVERIFY(space::edit(doc, solid, "cam eye=4,5,4 target=0,0.5,0", "look"));
        QVERIFY(space::perspectiveGuides(doc, solid));
        g = doc.scene().guides.first();
        QVERIFY(g.type == Guide::Type::Perspective3Bird);
        QVERIFY(g.horizonY < -500 && g.vp3.y() > 500);
        QVERIFY(space::edit(doc, solid, "cam ortho=3", "flat"));
        QString error;
        QVERIFY(!space::perspectiveGuides(doc, solid, &error));
        QVERIFY(!error.isEmpty());
    }
};

QTEST_MAIN(TestSpaceDraw)
#include "tst_space_draw.moc"
