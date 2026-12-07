#include "core/Document.h"
#include "panels/functions/FunctionCurvesPanel.h"

#include <QTest>

using namespace wp;

class TestFunctions : public QObject {
    Q_OBJECT

    static constexpr int X = int(Channel::PosX);

    struct Fixture {
        Document doc;
        AppContext ctx;
        FunctionCurvesPanel *panel = nullptr;
        Layer *layer = nullptr;
        Fixture()
        {
            ctx.doc = &doc;
            panel = new FunctionCurvesPanel(ctx);
            layer = doc.currentLayer();
            AnimatedValue &x = layer->transform.channel(Channel::PosX);
            x.setKey(0, 0);
            x.setKey(10, 100);
            x.setKey(20, 50);
            doc.notifyLayerChanged(layer->uid);
        }
        ~Fixture() { delete panel; }
        const AnimatedValue &px() const { return layer->transform.channel(Channel::PosX); }
    };

private slots:
    void listsChannels()
    {
        Fixture f;
        const QVector<int> ids = f.panel->listedChannels();
        QCOMPARE(ids.size(), kChannelCount + 4);
        QVERIFY(f.panel->channelVisible(X)); // animated -> shown
        QVERIFY(!f.panel->channelVisible(int(Channel::Opacity)));
        f.panel->setChannelVisible(int(Channel::Opacity), true);
        QVERIFY(f.panel->visibleChannels().contains(int(Channel::Opacity)));
        QCOMPARE(FunctionCurvesPanel::channelOf(FunctionCurvesPanel::cameraChannelId(Channel::ScaleX)),
            Channel::ScaleX);
    }

    void moveKeysTimeAndValue()
    {
        Fixture f;
        f.panel->selectKey({ X, 10 });
        QCOMPARE(f.panel->moveKeys(3, 25.0), 3);
        QVERIFY(f.px().hasKey(13));
        QVERIFY(!f.px().hasKey(10));
        QCOMPARE(f.px().key(13)->value, 125.0);
        QCOMPARE(f.panel->selectedKeys().value(0).frame, 13);
        f.doc.undoStack()->undo();
        QVERIFY(f.px().hasKey(10));
        QCOMPARE(f.px().key(10)->value, 100.0);
    }

    void moveKeysClampsOverlap()
    {
        Fixture f;
        f.panel->selectKey({ X, 10 });
        QCOMPARE(f.panel->moveKeys(10, 0), 9); // 20 is taken: stops at 19
        QVERIFY(f.px().hasKey(19));
        f.panel->selectKey({ X, 0 });
        QCOMPARE(f.panel->moveKeys(-5, 0), 0); // can't go below 0
        QVERIFY(f.px().hasKey(0));
    }

    void dragIsOneUndoStep()
    {
        Fixture f;
        f.panel->selectKey({ X, 10 });
        const int before = f.doc.undoStack()->count();
        f.panel->moveKeys(1, 0, QStringLiteral("drag"));
        f.panel->moveKeys(1, 5, QStringLiteral("drag"));
        f.panel->moveKeys(2, 5, QStringLiteral("drag"));
        QCOMPARE(f.doc.undoStack()->count(), before + 1);
        QVERIFY(f.px().hasKey(14));
        QCOMPARE(f.px().key(14)->value, 110.0);
        f.doc.undoStack()->undo();
        QVERIFY(f.px().hasKey(10));
        QCOMPARE(f.px().key(10)->value, 100.0);
        f.doc.undoStack()->redo();
        QVERIFY(f.px().hasKey(14));
    }

    void interpolation()
    {
        Fixture f;
        f.panel->selectKey({ X, 0 });
        f.panel->setInterpolation(Interpolation::Constant);
        QCOMPARE(f.px().key(0)->interp, Interpolation::Constant);
        QCOMPARE(f.px().valueAt(5), 0.0);
        f.panel->setInterpolation(Interpolation::Linear);
        QCOMPARE(f.px().valueAt(5), 50.0);
        f.doc.undoStack()->undo();
        QCOMPARE(f.px().key(0)->interp, Interpolation::Constant);
    }

    void handleEditingTurnsOffAutoTangents()
    {
        Fixture f;
        f.panel->selectKey({ X, 10 });
        QVERIFY(f.px().key(10)->autoTangents);
        QVERIFY(f.panel->setHandle({ X, 10 }, true, QPointF(4, 30)));
        const Keyframe *k = f.px().key(10);
        QVERIFY(!k->autoTangents);
        QCOMPARE(k->outHandle, QPointF(4, 30));
        // Colinear in-handle keeps its length, points the opposite way.
        QVERIFY(k->inHandle.x() < 0 && k->inHandle.y() < 0);
        QVERIFY(qAbs(k->inHandle.y() / k->inHandle.x() - 30.0 / 4.0) < 1e-6);
        // Breaking symmetry leaves the other side alone.
        const QPointF inBefore = k->inHandle;
        QVERIFY(f.panel->setHandle({ X, 10 }, true, QPointF(2, -10), true));
        QCOMPARE(f.px().key(10)->inHandle, inBefore);
        // Handle x is clamped inside the segment.
        QVERIFY(f.panel->setHandle({ X, 10 }, true, QPointF(99, 0), true));
        QCOMPARE(f.px().key(10)->outHandle.x(), 10.0);
        // Edge keys have no outer handle.
        QVERIFY(!f.panel->setHandle({ X, 0 }, false, QPointF(-1, 0)));
    }

    void doubleClickAddsKey()
    {
        Fixture f;
        const double expected = f.px().valueAt(5);
        QVERIFY(f.panel->addKey(X, 5));
        QVERIFY(f.px().hasKey(5));
        QCOMPARE(f.px().key(5)->value, expected);
        QVERIFY(!f.panel->addKey(X, 5)); // already a key
        QCOMPARE(f.panel->selectedKeys().size(), 1);
        f.doc.undoStack()->undo();
        QVERIFY(!f.px().hasKey(5));
        // Adding to a static channel animates it and shows it.
        QVERIFY(!f.layer->transform.channel(Channel::PosY).isAnimated());
        QVERIFY(f.panel->addKey(int(Channel::PosY), 4));
        QVERIFY(f.panel->channelVisible(int(Channel::PosY)));
    }

    void deleteKeys()
    {
        Fixture f;
        f.panel->selectKeys({ { X, 10 }, { X, 20 } });
        QCOMPARE(f.panel->deleteSelectedKeys(), 2);
        QCOMPARE(f.px().keys().size(), 1);
        QVERIFY(f.panel->selectedKeys().isEmpty());
        f.doc.undoStack()->undo();
        QCOMPARE(f.px().keys().size(), 3);
    }

    void cameraChannels()
    {
        Fixture f;
        const int zoom = FunctionCurvesPanel::cameraChannelId(Channel::ScaleX);
        QVERIFY(zoom >= FunctionCurvesPanel::kCameraBase);
        QVERIFY(f.panel->addKey(zoom, 0));
        QVERIFY(f.doc.scene().camera.channel(Channel::ScaleX).hasKey(0));
        QVERIFY(f.panel->addKey(zoom, 10));
        f.panel->selectKey({ zoom, 10 });
        f.panel->moveKeys(2, 0.5);
        QVERIFY(f.doc.scene().camera.channel(Channel::ScaleX).hasKey(12));
        QCOMPARE(f.doc.scene().camera.channel(Channel::ScaleX).key(12)->value, 1.5);
        f.doc.undoStack()->undo();
        QVERIFY(f.doc.scene().camera.channel(Channel::ScaleX).hasKey(10));
        // Layer and camera keys never share a selection.
        f.panel->selectKey({ X, 0 }, true);
        QCOMPARE(f.panel->selectedKeys().size(), 1);
        QCOMPARE(f.panel->selectedKeys().value(0).channel, X);
    }

    void easeSelected()
    {
        Fixture f;
        f.panel->selectKey({ X, 10 });
        f.panel->applyEase(50, 25);
        const Keyframe *k = f.px().key(10);
        QCOMPARE(k->outHandle, QPointF(5, 0));
        QCOMPARE(k->inHandle, QPointF(-2.5, 0));
        QVERIFY(!k->autoTangents);
        f.panel->applyEasePreset(FunctionCurvesPanel::EasePreset::Linear);
        f.panel->selectKeys({ { X, 10 }, { X, 20 } });
        f.panel->applyEasePreset(FunctionCurvesPanel::EasePreset::Linear);
        QVERIFY(qAbs(f.px().valueAt(15) - 75.0) < 0.5); // chord: on the straight line 100 -> 50
        f.panel->flattenTangents();
        QCOMPARE(f.px().key(10)->outHandle.y(), 0.0);
        f.panel->setAutoTangents();
        QVERIFY(f.px().key(10)->autoTangents);
    }

    void easeRangeAcrossChannels()
    {
        Fixture f;
        AnimatedValue &y = f.layer->transform.channel(Channel::PosY);
        y.setKey(0, 0);
        y.setKey(12, 10);
        const int before = f.doc.undoStack()->count();
        const int n = FunctionCurvesPanel::applyEaseToRange(&f.doc, f.layer->uid, 0, 10, 100, 0);
        QCOMPARE(n, 3); // X: 0 and 10, Y: 0
        QCOMPARE(f.doc.undoStack()->count(), before + 1);
        QCOMPARE(f.px().key(0)->outHandle, QPointF(10, 0));
        QCOMPARE(f.px().key(10)->outHandle, QPointF(10, 0));
        QCOMPARE(f.px().key(10)->inHandle, QPointF(0, 0));
        QVERIFY(f.px().key(20)->autoTangents); // outside the range
        QCOMPARE(y.key(0)->outHandle, QPointF(12, 0));
        QVERIFY(y.key(12)->autoTangents);
        f.doc.undoStack()->undo();
        QVERIFY(f.px().key(10)->autoTangents);
        QCOMPARE(FunctionCurvesPanel::applyEaseToRange(&f.doc, f.layer->uid, 30, 40, 50, 50), 0);
    }

    void numericFields()
    {
        Fixture f;
        f.panel->selectKey({ X, 10 });
        QVERIFY(f.panel->setSelectedKeyFrame(12));
        QVERIFY(f.px().hasKey(12));
        QVERIFY(f.panel->setSelectedKeyValue(7.5));
        QCOMPARE(f.px().key(12)->value, 7.5);
        QVERIFY(!f.panel->setSelectedKeyFrame(20)); // blocked by the key at 20
    }

    void robustness()
    {
        Document doc;
        AppContext ctx;
        ctx.doc = &doc;
        FunctionCurvesPanel panel(ctx);
        panel.frameAll();
        QCOMPARE(panel.moveKeys(1, 1), 0);
        QVERIFY(!panel.addKey(-5, 1));
        doc.currentLayer()->locked = true;
        doc.notifyLayerChanged(doc.currentLayerUid());
        QVERIFY(!panel.canEdit(X));
        QVERIFY(!panel.addKey(X, 3));
        doc.resetScene(Scene::createDefault());
        QVERIFY(panel.listedChannels().size() >= 4);
    }
};

QTEST_MAIN(TestFunctions)
#include "tst_functions.moc"
