// The camera found again from lines along the floor.

#include "app/space/SpaceDoc.h"
#include "app/space/SpaceInsert.h"
#include "app/space/SpaceMatch.h"
#include "core/Document.h"
#include "core/Scene.h"

#include <QtTest>

using namespace wp;
using wp::space::operator-;

class TestSpaceMatch : public QObject {
    Q_OBJECT

private slots:
    void linesAlongTheFloorGiveTheCameraBack_data()
    {
        QTest::addColumn<QString>("camera");
        QTest::newRow("cornerwise") << "cam eye=4,2.5,5 target=0,0.6,0 lens=40 roll=0";
        QTest::newRow("long lens from the left") << "cam eye=-7,1.5,6 target=0,1,0 lens=80 roll=0";
        QTest::newRow("leaning") << "cam eye=3,3,3 target=0,0,0 lens=30 roll=12";
    }

    void linesAlongTheFloorGiveTheCameraBack()
    {
        QFETCH(QString, camera);
        Document doc;
        QVERIFY(space::insertShape(doc, "cube"));
        const Uid layer = doc.currentLayerUid();
        QVERIFY(space::edit(doc, layer, camera, "camera"));
        const auto scene = doc.layer(layer)->generator.space;
        const WpSpaceView view = space::frameView({ doc.scene().width, doc.scene().height });
        const QTransform toStage = space::pictureToStage(doc, *doc.layer(layer), 0);
        const auto seen = [&](double x, double y, double z) {
            const double p[3] = { x, y, z };
            double out[3] = {};
            wp_space_project(scene->handle(), &view, "", p, out);
            return toStage.map(QPointF(out[0], out[1]));
        };
        const QVector<QLineF> lines { { seen(-1, 0, -1), seen(1, 0, -1) }, { seen(-1, 0, 1), seen(1, 0, 1) },
            { seen(-1, 0, -1), seen(-1, 0, 1) }, { seen(1, 0, -1), seen(1, 0, 1) } };
        const QPointF corners[3] = { seen(0, 0, 0), seen(1, 0, 1), seen(0, 1, 0) };
        const QJsonObject before = space::outline(*scene).value("camera").toObject();

        // Another camera altogether, then matched again.
        QVERIFY(space::edit(doc, layer, "cam eye=0,1,8 target=0,1,0 lens=50 roll=0", "away"));
        QString error;
        QVERIFY2(space::matchCamera(doc, layer, lines, &error), qPrintable(error));
        const auto found = doc.layer(layer)->generator.space;
        const QJsonObject now = space::outline(*found).value("camera").toObject();
        QVERIFY2(std::abs(now.value("lens").toDouble() - before.value("lens").toDouble()) < 0.5,
            qPrintable(QString::number(now.value("lens").toDouble())));
        const auto way = [](const QJsonObject &c) {
            return space::normalised(space::vecOf(c.value("target")) - space::vecOf(c.value("eye")));
        };
        QVERIFY(space::length(way(now) - way(before)) < 0.005);
        QVERIFY(std::abs(now.value("roll").toDouble() - before.value("roll").toDouble()) < 0.3);
        // Upright and floor lines lie as they did. The floor's middle stays
        // where the camera in between saw it, so directions are compared.
        const auto after = [&](double x, double y, double z) {
            const double p[3] = { x, y, z };
            double out[3] = {};
            wp_space_project(found->handle(), &view, "", p, out);
            return toStage.map(QPointF(out[0], out[1]));
        };
        const double lean = QLineF(corners[0], corners[2]).angleTo(QLineF(after(0, 0, 0), after(0, 1, 0)));
        QVERIFY2(std::min(lean, 360 - lean) < 8, qPrintable(QString::number(lean)));
    }

    void linesThatFitNoCameraAreSaidSo()
    {
        Document doc;
        QVERIFY(space::insertShape(doc, "cube"));
        const Uid layer = doc.currentLayerUid();
        const auto scene = doc.layer(layer)->generator.space;
        QString error;
        const QVector<QLineF> parallel { { 0, 0, 200, 0 }, { 0, 100, 200, 100 }, { 0, 0, 100, 200 }, { 300, 0, 100, 200 } };
        QVERIFY(!space::matchCamera(doc, layer, parallel, &error));
        QVERIFY(!error.isEmpty());
        QVERIFY(doc.layer(layer)->generator.space == scene);
    }
};

QTEST_MAIN(TestSpaceMatch)
#include "tst_space_match.moc"
