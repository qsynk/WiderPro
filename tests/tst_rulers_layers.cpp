// Rulers that belong to a layer (G53), with angle steps and marks (G52).
#include "agent/Wpl.h"
#include "core/Document.h"
#include "guides/GuideMath.h"
#include "io/ProjectIO.h"

#include <QImage>
#include <QPainter>
#include <QTemporaryDir>
#include <QtTest>

using namespace wp;

class tst_RulersLayers : public QObject {
    Q_OBJECT

private slots:
    void anAngleStepGivesASetSquare()
    {
        Guide g = Guide::create(Guide::Type::Ruler);
        g.angle = 0;
        g.angleStep = 30;
        const QPointF to = guides::constrain({ g }, {}, QPointF(100, 55));
        const double angle = std::atan2(to.y(), to.x()) * 180 / 3.14159265358979;
        QCOMPARE(std::lround(angle), 30L);
        g.angleStep = 0;
        QCOMPARE(guides::constrain({ g }, {}, QPointF(100, 55)).y(), 0.0);
    }

    void aLinkedRulerHoldsOnItsLayerAndFolder()
    {
        Document doc;
        doc.resetScene(Scene::createDefault());
        Layer *first = doc.currentLayer();
        Guide own = Guide::create(Guide::Type::Ruler);
        own.layer = first->uid;
        const Guide all = Guide::create(Guide::Type::Ruler);
        QCOMPARE(guides::forLayer({ own, all }, first).size(), 2);
        const Layer *other = doc.addLayer(LayerType::Drawing);
        QCOMPARE(guides::forLayer({ own, all }, other).size(), 1);
        Layer *folder = doc.addLayer(LayerType::Group);
        doc.moveLayer(other->uid, folder->uid, 0);
        own.layer = folder->uid;
        QCOMPARE(guides::forLayer({ own, all }, doc.layer(other->uid)).size(), 2);
    }

    void marksAreDrawn()
    {
        Guide g = Guide::create(Guide::Type::Ruler);
        g.origin = {};
        g.angle = 0;
        g.spacing = 50;
        const auto drawn = [&g] {
            QImage img(200, 40, QImage::Format_ARGB32_Premultiplied);
            img.fill(Qt::transparent);
            QPainter p(&img);
            guides::paint(p, { g }, QTransform::fromTranslate(0, 20), img.rect(), false);
            return img;
        };
        QCOMPARE(qAlpha(drawn().pixel(50, 15)), 0);
        g.marks = Guide::Marks::Equal;
        QVERIFY(qAlpha(drawn().pixel(50, 15)) + qAlpha(drawn().pixel(49, 15)) > 0);
        QCOMPARE(qAlpha(drawn().pixel(69, 17)), 0);
        g.marks = Guide::Marks::Golden;
        QVERIFY(qAlpha(drawn().pixel(69, 17)) + qAlpha(drawn().pixel(68, 17)) > 0);
    }

    void clientsSetRulersAndTheyAreSaved()
    {
        Document doc;
        doc.resetScene(Scene::createDefault());
        auto r = agent::draw(doc, QStringLiteral("ruler 500 500 30 step=15 golden=200"), nullptr, nullptr);
        QVERIFY2(!r.error, qPrintable(r.text));
        QCOMPARE(doc.scene().guides.size(), 1);
        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("g.wpro"));
        QString error;
        QVERIFY2(io::saveScene(doc.scene(), path, &error), qPrintable(error));
        const auto back = io::loadScene(path, &error);
        QVERIFY(back && back->guides.size() == 1);
        QCOMPARE(back->guides[0].angleStep, 15.0);
        QCOMPARE(back->guides[0].marks, Guide::Marks::Golden);
        QVERIFY(!agent::draw(doc, QStringLiteral("ruler rm all"), nullptr, nullptr).error);
        QVERIFY(doc.scene().guides.isEmpty());
    }
};

QTEST_MAIN(tst_RulersLayers)
#include "tst_rulers_layers.moc"
