// Scenery made by the program, and objects of one's own.

#include "app/space/SpaceDoc.h"
#include "app/space/SpaceProps.h"
#include "core/Document.h"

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
