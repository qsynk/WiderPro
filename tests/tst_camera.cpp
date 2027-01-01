#include "agent/Mcp.h"
#include "canvas/CanvasView.h"
#include "core/CanvasSize.h"
#include "core/CelTiming.h"
#include "core/Document.h"
#include "panels/timeline/TimelinePanel.h"
#include "io/ProjectIO.h"
#include "render/Renderer.h"
#include "tools/camera/CameraInset.h"
#include "tools/camera/CameraOptions.h"
#include "tools/camera/CameraSwitches.h"
#include "tools/camera/CameraTrack.h"
#include "tools/camera/DepthView.h"
#include "tools/ToolManager.h"
#include "tools/camera/CameraTool.h"
#include "tools/camera/LookThrough.h"

#include <QJsonArray>
#include <QMenu>
#include <QtTest>

#include <memory>

using namespace wp;

namespace {
    // A canvas with the camera tool on it.
    struct Desk {
        Document doc;
        CanvasView canvas { &doc };
        ToolManager tools { &doc, &canvas };
        CameraTool *tool = nullptr;

        Desk()
        {
            canvas.setToolManager(&tools);
            canvas.resize(1200, 800);
            canvas.show();
            canvas.setZoom(0.3);
            tools.setCurrentTool(QStringLiteral("camera"));
            tool = qobject_cast<CameraTool *>(tools.currentTool());
        }
        ToolEvent at(const QPointF &view, Qt::MouseButton button = Qt::LeftButton) const
        {
            ToolEvent e;
            e.viewPos = view;
            e.stagePos = canvas.mapToStage(view);
            e.button = button;
            e.buttons = button;
            return e;
        }
        void drag(const QPointF &from, const QPointF &to)
        {
            tool->press(at(from));
            tool->move(at((from + to) / 2));
            tool->move(at(to));
            tool->release(at(to));
        }
        double value(Channel c, int frame) const
        {
            return doc.scene().camera.channel(c).valueAt(frame);
        }
        QPointF onStage(const QPointF &stage) const { return canvas.mapToView(stage); }
    };

    bool close(double a, double b, double by = 1.0) { return std::abs(a - b) <= by; }

    // A layer that flies right from 0 to 800 in the first 12 frames and rests.
    Layer *flyer(Document &doc, int frames = 60)
    {
        doc.setSceneSettings(1920, 1080, 24, frames, Qt::white);
        Layer *l = doc.currentLayer();
        const Uid uid = l->uid;
        doc.modifyTransform(uid, "fly", [](LayerTransform &t) {
            AnimatedValue &x = t.channel(Channel::PosX);
            x.setKey(0, 0);
            x.setKey(12, 800);
            x.setInterpolation(0, Interpolation::Linear);
        });
        Drawing d;
        d.name = QStringLiteral("1");
        VectorStroke stroke;
        stroke.points = { { QPointF(-30, -20) }, { QPointF(30, 20) } };
        d.layer(ArtLayer::Line).strokes.push_back(stroke);
        doc.setDrawing(uid, d, "art");
        doc.exposeDrawing(uid, 0, frames - 1, d.name);
        return doc.layer(uid);
    }

    void follow(Document &doc, const std::function<void(CameraFollow &)> &fn)
    {
        doc.modifyCameraState("follow", [&](CameraState &s) { fn(s.rig.follow); });
    }

    void followLayer(Document &doc, const Layer *l, double closeness = 60)
    {
        follow(doc, [&](CameraFollow &f) {
            f.target = CameraFollow::Target::Layer;
            f.layer = l->uid;
            f.closeness = closeness;
        });
    }

    QPointF lookAt(const Document &doc, int frame)
    {
        return doc.scene().cameraMatrixAt(frame).map(QPointF());
    }

    // A butterfly that is a new drawing on every second frame, wings open and
    // wings up in turn, on a striped background.
    QPointF wingPath(int frame) { return { -500.0 + frame * 22, 100 * std::sin(frame / 7.0) }; }

    Layer *butterfly(Document &doc, int frames)
    {
        doc.setSceneSettings(1920, 1080, 24, frames, Qt::white);
        const Uid uid = doc.currentLayer()->uid;
        doc.layer(uid)->artMode.fill(ArtMode::Vector);
        for (int f = 0; f < frames; f += 2) {
            Drawing d;
            d.name = QString::number(f / 2 + 1);
            const QPointF c = wingPath(f);
            const bool open = (f / 2) % 2 == 0;
            const double wide = open ? 70 : 30, high = open ? 45 : 75;
            const auto line = [&](QPointF a, QPointF b, float width) {
                VectorStroke s;
                s.width = width;
                s.smooth = false;
                s.points = { { c + a }, { c + b } };
                d.layer(ArtLayer::Line).strokes.push_back(s);
            };
            line({ 0, -35 }, { 0, 40 }, 12); // The body stays
            line({ -wide, -high }, { 0, 0 }, 16);
            line({ wide, -high }, { 0, 0 }, 16);
            line({ -wide * 0.6, 40 }, { 0, 10 }, 10);
            line({ wide * 0.6, 40 }, { 0, 10 }, 10);
            doc.setDrawing(uid, d, "art");
            doc.exposeDrawing(uid, f, std::min(f + 1, frames - 1), d.name);
        }
        return doc.layer(uid);
    }
}

class TestCamera : public QObject {
    Q_OBJECT

private slots:
    void toolIsThere()
    {
        Desk d;
        QVERIFY(d.tool);
    }

    void dragInsideMovesAsOneStep()
    {
        Desk d;
        const int before = d.doc.undoStack()->count();
        d.drag(d.onStage({ 100, 100 }), d.onStage({ 400, 250 }));
        QVERIFY(close(d.value(Channel::PosX, 0), 300));
        QVERIFY(close(d.value(Channel::PosY, 0), 150));
        QVERIFY(d.doc.scene().camera.channel(Channel::PosX).hasKey(0)); // Auto key
        QCOMPARE(d.doc.undoStack()->count(), before + 1);
        d.doc.undoStack()->undo();
        QVERIFY(!d.doc.scene().camera.isAnimated());
    }

    void aClickChangesNothing()
    {
        Desk d;
        d.drag(d.onStage({ 100, 100 }), d.onStage({ 100, 100 }));
        QCOMPARE(d.doc.undoStack()->count(), 0);
    }

    void withoutAutoKeyTheWholeMoveShifts()
    {
        Desk d;
        d.doc.modifyCamera("keys", [](LayerTransform &t) {
            t.channel(Channel::PosX).setKey(0, 0);
            t.channel(Channel::PosX).setKey(20, 200);
        });
        ViewOptions v = d.doc.viewOptions();
        v.animateMode = false;
        d.doc.setViewOptions(v);
        d.doc.setCurrentFrame(20);
        d.drag(d.onStage({ 400, 200 }), d.onStage({ 450, 200 }));
        QVERIFY(close(d.value(Channel::PosX, 0), 50));
        QVERIFY(close(d.value(Channel::PosX, 20), 250));
        QCOMPARE(d.doc.scene().camera.keyFrames(), (QList<int> { 0, 20 }));
    }

    void cornerZoomsKeepingProportions()
    {
        Desk d;
        const QPointF corner = d.tool->frameInView()[2];
        const QPointF centre = d.onStage({ 0, 0 });
        d.drag(corner, centre + (corner - centre) / 2);
        QVERIFY(close(d.value(Channel::ScaleX, 0), 0.5, 0.01));
        QCOMPARE(d.value(Channel::ScaleX, 0), d.value(Channel::ScaleY, 0));
        QCOMPARE(d.doc.undoStack()->count(), 1);
    }

    void theRoundHandleTurns()
    {
        Desk d;
        const QPointF centre = d.onStage({ 0, 0 });
        const QPointF handle = d.tool->turnHandle();
        const double r = QLineF(centre, handle).length();
        d.drag(handle, centre + QPointF(r, 0)); // A quarter turn clockwise
        QVERIFY(close(d.value(Channel::Rotation, 0), 90, 0.5));
    }

    void wheelZoomsInsideTheFrameOnly()
    {
        Desk d;
        QVERIFY(d.tool->wheel(d.at(d.onStage({ 0, 0 })), 1));
        QVERIFY(d.tool->wheel(d.at(d.onStage({ 0, 0 })), 1));
        QVERIFY(close(d.value(Channel::ScaleX, 0), 1 / 1.21, 0.001));
        QCOMPARE(d.doc.undoStack()->count(), 1); // One burst
        QVERIFY(!d.tool->wheel(d.at(QPointF(2, 2)), 1));
    }

    void keysCanBeDraggedAndChanged()
    {
        Desk d;
        d.doc.modifyCamera("keys", [](LayerTransform &t) {
            t.channel(Channel::PosX).setKey(0, -600);
            t.channel(Channel::PosX).setKey(40, 600);
            t.channel(Channel::PosY).setKey(0, 0);
            t.channel(Channel::PosY).setKey(40, 0);
        });
        d.doc.setCurrentFrame(20);
        QVERIFY(d.tool->hitTest(d.tool->keyInView(40)).part == CameraTool::Part::Key);
        d.drag(d.tool->keyInView(40), d.tool->keyInView(40) + QPointF(0, 60));
        QVERIFY(close(d.value(Channel::PosY, 40), 200, 2));
        QCOMPARE(d.value(Channel::PosY, 0), 0.0);

        std::unique_ptr<QMenu> menu(d.tool->keyMenu(0, nullptr));
        const auto choose = [&](const char *text) {
            for (QAction *a : menu->actions())
                if (a->text() == QLatin1String(text)) {
                    a->trigger();
                    return true;
                }
            return false;
        };
        QVERIFY(choose("Hold"));
        QCOMPARE(d.value(Channel::PosX, 20), -600.0);
        QVERIFY(choose("Straight"));
        QVERIFY(close(d.value(Channel::PosX, 10), -300, 0.01));
        QVERIFY(choose("Ease in and out"));
        QVERIFY(d.value(Channel::PosX, 10) < -320); // Starts softly
        QVERIFY(choose("Copy to this frame"));
        QCOMPARE(d.value(Channel::PosX, 20), -600.0);
        QVERIFY(choose("Delete key"));
        QVERIFY(!d.doc.scene().camera.channel(Channel::PosX).hasKey(0));
    }

    void escapeGivesTheGestureBack()
    {
        Desk d;
        d.tool->press(d.at(d.onStage({ 0, 100 })));
        d.tool->move(d.at(d.onStage({ 200, 100 })));
        d.tool->cancel();
        QCOMPARE(d.value(Channel::PosX, 0), 0.0);
    }

    void lookingThroughMovesTheCameraLikeAHand()
    {
        Desk d;
        LookThrough::toggle(&d.canvas);
        LookThrough *look = LookThrough::of(&d.canvas);
        QVERIFY(look);
        const double perPixel = d.doc.scene().width / look->pictureRect().width();
        look->pressAt(look->pictureRect().center(), Qt::LeftButton);
        look->moveTo(look->pictureRect().center() + QPointF(40, 0));
        look->release();
        // The picture follows the hand, so the camera went left.
        QVERIFY(close(d.value(Channel::PosX, 0), -40 * perPixel));
        QCOMPARE(d.doc.undoStack()->count(), 1);

        const QPointF at = look->pictureRect().center() + QPointF(100, 50);
        const auto stageUnder = [&] {
            const double s = d.doc.scene().width / look->pictureRect().width();
            return d.doc.scene().cameraMatrixAt(0).map((at - look->pictureRect().center()) * s);
        };
        const QPointF held = stageUnder();
        look->zoomBy(3, at);
        QVERIFY(d.value(Channel::ScaleX, 0) < 0.8);
        QVERIFY(QLineF(stageUnder(), held).length() < 0.5);
        LookThrough::toggle(&d.canvas);
        QVERIFY(!LookThrough::of(&d.canvas));
    }

    void followingIsSoftAndNeverPasses()
    {
        Document doc;
        followLayer(doc, flyer(doc));
        double last = lookAt(doc, 0).x();
        QVERIFY(close(last, 0));
        for (int f = 1; f < 60; ++f) {
            const double x = lookAt(doc, f).x();
            QVERIFY2(x >= last - 1e-9 && x <= 800 + 1e-9, qPrintable(QString::number(x)));
            last = x;
        }
        QVERIFY(lookAt(doc, 12).x() < 790); // It lags behind
        QVERIFY(close(last, 800, 2)); // And arrives
        follow(doc, [](CameraFollow &f) { f.closeness = 100; });
        for (int f = 0; f < 60; ++f)
            QVERIFY(close(lookAt(doc, f).x(), std::min(f, 12) * 800.0 / 12, 0.01));
    }

    void lookAheadRunsInFront()
    {
        Document doc;
        followLayer(doc, flyer(doc), 100);
        follow(doc, [](CameraFollow &f) { f.lookAhead = 3; });
        QVERIFY(close(lookAt(doc, 3).x(), 400, 0.01));
    }

    void insideTheDeadZoneNothingMoves()
    {
        Document doc;
        followLayer(doc, flyer(doc), 100);
        follow(doc, [](CameraFollow &f) { f.deadZone = 40; }); // 384 to each side
        QCOMPARE(lookAt(doc, 5).x(), 0.0);
        QVERIFY(close(lookAt(doc, 30).x(), 800 - 384, 0.01));
    }

    void theBorderIsNeverCrossed()
    {
        Document doc;
        followLayer(doc, flyer(doc), 80);
        const QRectF border(-1200, -700, 2500, 1400);
        follow(doc, [&](CameraFollow &f) { f.border = border; });
        doc.modifyCameraState("shake", [](CameraState &s) {
            s.shake.enabled = true;
            s.shake.amplitude = 200;
            s.shake.rotation = 0;
        });
        for (int f = 0; f < 60; ++f) {
            const QRectF frame = doc.scene().cameraMatrixAt(f).mapRect(doc.scene().cameraRect());
            QVERIFY(frame.left() >= border.left() - 1e-6 && frame.right() <= border.right() + 1e-6);
            QVERIFY(frame.top() >= border.top() - 1e-6 && frame.bottom() <= border.bottom() + 1e-6);
        }
    }

    void onlyTheChosenFramesAndAxes()
    {
        Document doc;
        Layer *l = flyer(doc);
        followLayer(doc, l, 100);
        doc.modifyTransform(l->uid, "down", [](LayerTransform &t) { t.channel(Channel::PosY).setBaseValue(200); });
        follow(doc, [](CameraFollow &f) {
            f.from = 20;
            f.to = 40;
            f.blendIn = 4;
            f.vertical = false;
        });
        QCOMPARE(lookAt(doc, 10), QPointF());
        QCOMPARE(lookAt(doc, 45), QPointF());
        QCOMPARE(lookAt(doc, 30), QPointF(800, 0));
        const double rising = lookAt(doc, 21).x();
        QVERIFY(rising > 10 && rising < 790);
    }

    void changesToTheTargetReachTheCamera()
    {
        Document doc;
        Layer *l = flyer(doc);
        followLayer(doc, l, 100);
        QCOMPARE(lookAt(doc, 30).x(), 800.0);
        doc.modifyTransform(l->uid, "further", [](LayerTransform &t) { t.channel(Channel::PosX).setKey(12, 500); });
        QCOMPARE(lookAt(doc, 30).x(), 500.0);
        doc.undoStack()->undo();
        QCOMPARE(lookAt(doc, 30).x(), 800.0);
    }

    void bakedKeysGiveTheSamePicture()
    {
        Document doc;
        followLayer(doc, flyer(doc), 55);
        doc.modifyCameraState("more", [](CameraState &s) {
            s.shake.enabled = true;
            s.rig.follow.border = QRectF(-1000, -600, 2700, 1200);
            s.move.channel(Channel::ScaleX).setKey(0, 0.7);
            s.move.channel(Channel::ScaleY).setKey(0, 0.7);
            s.move.channel(Channel::ScaleX).setKey(59, 1.0);
            s.move.channel(Channel::ScaleY).setKey(59, 1.0);
        });
        QVector<QTransform> before;
        for (int f = 0; f < 60; ++f)
            before.push_back(doc.scene().cameraMatrixAt(f));
        const QImage picture = Renderer::renderFrame(doc.scene(), 8, 0.25);
        const int steps = doc.undoStack()->index();
        CameraOptions options({ &doc, nullptr, nullptr, nullptr, nullptr });
        options.bake();
        QCOMPARE(doc.undoStack()->index(), steps + 1);
        QVERIFY(!doc.scene().rig.follow.enabled);
        for (int f = 0; f < 60; ++f) {
            const QTransform now = doc.scene().cameraMatrixAt(f);
            QVERIFY(QLineF(now.map(QPointF()), before[f].map(QPointF())).length() < 1e-6);
            QVERIFY(close(now.m11(), before[f].m11(), 1e-9));
        }
        QCOMPARE(Renderer::renderFrame(doc.scene(), 8, 0.25), picture);
        doc.undoStack()->undo();
        QVERIFY(doc.scene().rig.follow.enabled);
        QVERIFY(!doc.scene().camera.channel(Channel::PosX).isAnimated());
    }

    void followIsSavedAndOldFilesStayAsTheyWere()
    {
        Document doc;
        QVERIFY(!io::sceneToJson(doc.scene()).value("scene").toObject().contains("cameraRig"));
        followLayer(doc, flyer(doc), 35);
        follow(doc, [](CameraFollow &f) {
            f.from = 3;
            f.deadZone = 10;
            f.blendOut = 6;
            f.offset = { 40, -20 };
        });
        const auto loaded = io::sceneFromJson(io::sceneToJson(doc.scene()));
        QVERIFY(loaded);
        QVERIFY(loaded->rig.follow == doc.scene().rig.follow);
        for (int f = 0; f < 60; f += 7)
            QCOMPARE(loaded->cameraMatrixAt(f), doc.scene().cameraMatrixAt(f));
        const auto copy = doc.scene().snapshot();
        QCOMPARE(copy->cameraMatrixAt(20), doc.scene().cameraMatrixAt(20));
    }

    void scrubbingTwoThousandFramesIsInstant()
    {
        Document doc;
        followLayer(doc, butterfly(doc, 2000), 60);
        QElapsedTimer clock;
        clock.start();
        double sum = 0;
        for (int f = 0; f < 2000; ++f)
            sum += lookAt(doc, f).x();
        const double first = clock.nsecsElapsed() / 1e6;
        clock.restart();
        for (int i = 0; i < 2000; ++i)
            sum += lookAt(doc, (i * 977) % 2000).x();
        const double again = clock.nsecsElapsed() / 1e6;
        qInfo("2000 frames: first pass %.1f ms, scrubbing %.2f ms (%f)", first, again, sum);
        QVERIFY(first < 2000); // Under 1 ms a frame, the path included
        QVERIFY(again < 200);
    }

    void trackingFindsAButterflyThroughBothDrawings()
    {
        Document doc;
        const Layer *l = butterfly(doc, 40);
        const QRectF box(wingPath(0) - QPointF(85, 90), QSizeF(170, 140));
        QElapsedTimer clock;
        clock.start();
        const TrackResult r = trackDrawing(doc.scene(), l->uid, box, 0, 39);
        qInfo("tracked %d frames in %lld ms", int(r.points.size()), clock.elapsed());
        QCOMPARE(r.lostAt, -1);
        QCOMPARE(r.points.size(), 40);
        double worst = 0;
        for (auto it = r.points.cbegin(); it != r.points.cend(); ++it)
            worst = std::max(worst,
                QLineF(it.value() - box.center(), wingPath(it.key() / 2 * 2) - wingPath(0)).length());
        qInfo("largest miss %.1f px", worst);
        QVERIFY(worst < 25);
    }

    void trackingSaysWhereItWasLost()
    {
        Document doc;
        const Layer *l = butterfly(doc, 20);
        const Uid uid = l->uid;
        doc.exposeDrawing(uid, 10, 19, QString());
        const TrackResult r = trackDrawing(
            doc.scene(), uid, QRectF(wingPath(0) - QPointF(85, 90), QSizeF(170, 140)), 0, 19);
        QCOMPARE(r.lostAt, 10);
    }

    void movesKeyTheCameraAndCanBeChanged()
    {
        Document doc;
        doc.setSceneSettings(1920, 1080, 24, 100, Qt::white);
        CameraOptions options({ &doc, nullptr, nullptr, nullptr, nullptr });
        const auto scale = [&](int f) { return doc.scene().camera.channel(Channel::ScaleX).valueAt(f); };
        const auto x = [&](int f) { return lookAt(doc, f).x(); };
        doc.setCurrentFrame(10);
        int steps = doc.undoStack()->index();
        options.addMove(CameraMove::PushIn, 31, CameraEase::Smooth);
        QCOMPARE(doc.undoStack()->index(), steps + 1);
        QCOMPARE(doc.scene().camera.keyFrames(), (QList<int> { 10, 40 }));
        QVERIFY(close(scale(10), 1, 1e-9));
        QVERIFY(close(scale(40), 1 / 1.4, 1e-9));
        QVERIFY(scale(13) > 1 - 0.3 * 0.1); // Starts softly
        QCOMPARE(scale(5), scale(10));
        // Again over the same frames: replaced, not piled up.
        options.addMove(CameraMove::PanRight, 31, CameraEase::Linear);
        QVERIFY(close(x(40) - x(10), 960 * scale(10)));
        QVERIFY(close(x(25) - x(10), 480 * scale(10)));

        options.addMove(CameraMove::ShakeStrong, 20, CameraEase::Smooth);
        QVERIFY(doc.scene().cameraShake.enabled);
        QCOMPARE(doc.scene().cameraShake.startFrame, 10);
        QCOMPARE(doc.scene().cameraShake.endFrame, 29);

        Layer *l = flyer(doc, 100);
        Q_UNUSED(l)
        doc.setCurrentFrame(50);
        options.addMove(CameraMove::FocusTo, 20, CameraEase::Smooth);
        QVERIFY(close(x(69), 800, 2));
        QVERIFY(scale(69) < 0.1); // Closed in on the small drawing
    }

    void farLayersMoveLess()
    {
        Document doc;
        Layer *l = flyer(doc);
        const Uid uid = l->uid;
        DepthView view(&doc);
        view.resize(300, view.sizeHint().height());
        const int steps = doc.undoStack()->index();
        QTest::mousePress(&view, Qt::LeftButton, {}, view.markOf(0).toPoint());
        const QPoint far(int(view.xOf(1000)), int(view.markOf(0).y()));
        QMouseEvent drag(QEvent::MouseMove, QPointF(far), QPointF(view.mapToGlobal(far)), Qt::NoButton,
            Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(&view, &drag);
        QTest::mouseRelease(&view, Qt::LeftButton, {}, far);
        QVERIFY(close(l->transform.channel(Channel::PosZ).baseValue(), 1000, 40));
        QCOMPARE(doc.undoStack()->index(), steps + 1);
        doc.modifyTransform(uid, "exact", [](LayerTransform &t) { t.channel(Channel::PosZ).setBaseValue(1000); });

        // With the camera at rest nothing changes.
        QCOMPARE(l->worldTransform(0), l->transform.matrixAt(0));
        doc.modifyCamera("pan", [](LayerTransform &t) { t.channel(Channel::PosX).setBaseValue(400); });
        // Half as far on screen as a near thing: the layer goes along half way.
        const QPointF shown = l->worldTransform(0).map(QPointF());
        QVERIFY(close(shown.x() - lookAt(doc, 0).x(), -200, 1e-6));

        // Following a far layer still puts it in the middle.
        followLayer(doc, l, 100);
        for (const int f : { 0, 6, 30 }) {
            const QPointF inFrame = doc.scene().cameraMatrixAt(f).inverted().map(
                l->worldTransform(f).map(QPointF()));
            QVERIFY2(QLineF(inFrame, QPointF()).length() < 0.01, qPrintable(QString::number(f)));
        }
        // And the picture of the saved file is the same.
        const auto loaded = io::sceneFromJson(io::sceneToJson(doc.scene()));
        QCOMPARE(loaded->findLayer(uid)->worldTransform(6), l->worldTransform(6));
        const auto copy = doc.scene().snapshot();
        QCOMPARE(copy->findLayer(uid)->worldTransform(6), l->worldTransform(6));
    }

    void twoCamerasSwitchAtAFrame()
    {
        Document doc;
        Layer *l = flyer(doc);
        Q_UNUSED(l)
        doc.modifyCamera("a", [](LayerTransform &t) { t.channel(Channel::PosX).setBaseValue(100); });
        const int steps = doc.undoStack()->index();
        QCOMPARE(cameras::add(doc, 20), 1);
        QCOMPARE(doc.undoStack()->index(), steps + 1);
        QCOMPARE(lookAt(doc, 30).x(), 100.0); // Starts where the picture was
        doc.modifyCameraState("b", [](CameraState &s) {
            s.transform(1).channel(Channel::PosX).setBaseValue(-300);
        });
        QCOMPARE(lookAt(doc, 19).x(), 100.0);
        QCOMPARE(lookAt(doc, 20).x(), -300.0);
        cameras::switchTo(doc, 40, 0);
        QCOMPARE(lookAt(doc, 45).x(), 100.0);
        // The export goes through the camera that is on.
        QVERIFY(Renderer::renderFrame(doc.scene(), 19, 0.2) != Renderer::renderFrame(doc.scene(), 20, 0.2));
        const auto loaded = io::sceneFromJson(io::sceneToJson(doc.scene()));
        QCOMPARE(loaded->rig.cuts, doc.scene().rig.cuts);
        for (const int f : { 0, 25, 50 })
            QCOMPARE(loaded->cameraMatrixAt(f), doc.scene().cameraMatrixAt(f));

        TimelineView view(&doc, nullptr);
        view.resize(1000, 200);
        CameraSwitchTrack track(&doc, &view);
        track.resize(1000, track.sizeHint().height());
        const int before = doc.undoStack()->index();
        const QPoint from(track.xOfFrame(40), 8), to(track.xOfFrame(30), 8);
        QTest::mousePress(&track, Qt::LeftButton, {}, from);
        for (const QPoint &at : { QPoint(track.xOfFrame(35), 8), to }) {
            QMouseEvent move(QEvent::MouseMove, QPointF(at), QPointF(at), Qt::NoButton, Qt::LeftButton,
                Qt::NoModifier);
            QCoreApplication::sendEvent(&track, &move);
        }
        QTest::mouseRelease(&track, Qt::LeftButton, {}, to);
        QCOMPARE(doc.scene().rig.cuts.keys(), (QList<int> { 20, 30 }));
        QCOMPARE(doc.undoStack()->index(), before + 1);

        cameras::remove(doc, 1);
        QCOMPARE(doc.scene().rig.cameraCount(), 1);
        QCOMPARE(lookAt(doc, 25).x(), 100.0);
        doc.undoStack()->undo();
        QCOMPARE(lookAt(doc, 25).x(), -300.0);
    }

    void theSmallViewShowsTheCamera()
    {
        Desk d;
        flyer(d.doc);
        CameraInset::toggle(&d.canvas);
        CameraInset *inset = CameraInset::of(&d.canvas);
        QVERIFY(inset);
        const QImage before = inset->picture();
        QVERIFY(!before.isNull());
        d.doc.modifyCamera("move", [](LayerTransform &t) { t.channel(Channel::PosX).setBaseValue(-40); });
        QTRY_VERIFY(inset->picture() != before);
        CameraInset::toggle(&d.canvas);
        QVERIFY(!CameraInset::of(&d.canvas));
    }

    void theBackgroundSizeCoversTheWholeMove()
    {
        Desk d;
        d.doc.modifyCamera("pan", [](LayerTransform &t) {
            t.channel(Channel::PosX).setKey(0, 0);
            t.channel(Channel::PosX).setKey(47, 1000);
        });
        QCOMPARE(d.tool->neededArea(), QRectF(-960, -540, 2920, 1080));
        // A far layer passes more slowly, so it may be smaller.
        d.doc.modifyTransform(d.doc.currentLayerUid(), "far",
            [](LayerTransform &t) { t.channel(Channel::PosZ).setBaseValue(1000); });
        QCOMPARE(d.tool->neededArea(), QRectF(-960, -540, 2420, 1080));
    }

    void theEdgeOfTheBackgroundIsNoticed()
    {
        Document doc;
        Drawing d;
        d.name = QStringLiteral("1");
        VectorStroke stroke;
        stroke.width = 2;
        stroke.points = { { QPointF(-1000, -600) }, { QPointF(1000, 600) } };
        d.layer(ArtLayer::Line).strokes.push_back(stroke);
        doc.setDrawing(doc.currentLayerUid(), d, "art");
        doc.exposeDrawing(doc.currentLayerUid(), 0, 47, d.name);
        QVERIFY(camera::background(doc.scene(), 0));
        QVERIFY(!camera::edgeSeen(doc.scene(), 0));
        doc.modifyCamera("pan", [](LayerTransform &t) { t.channel(Channel::PosX).setBaseValue(200); });
        QVERIFY(camera::edgeSeen(doc.scene(), 0));
    }

    void connectedClientsWorkTheCamera()
    {
        Document doc;
        Layer *l = flyer(doc);
        Q_UNUSED(l)
        AppContext ctx;
        ctx.doc = &doc;
        agent::McpSession session(ctx);
        const auto say = [&](const char *tool, const char *key, const QString &value) {
            const QJsonObject r = session.call(tool, { { key, value } });
            return r["content"].toArray().first().toObject()["text"].toString();
        };
        const auto run = [&](const QString &script) { return say("wp_do", "script", script); };
        const auto layers = say("wp_get", "what", "layers");
        const QString id = layers.section(' ', 0, 0);

        QString reply = run("cam look 500 500 200");
        QVERIFY2(reply.startsWith("ok"), qPrintable(reply));
        QCOMPARE(doc.scene().camera.channel(Channel::ScaleX).valueAt(0), 0.5);
        reply = run("cam follow " + id + " close=100 from=1 to=48");
        QVERIFY2(reply.startsWith("ok"), qPrintable(reply));
        QCOMPARE(lookAt(doc, 30).x(), 800.0);
        reply = run("fr 31\ncam follow off\ncam look 1000 500 100");
        reply = run(QStringLiteral("cam preset push-in from=10 to=30"));
        QVERIFY2(reply.startsWith("ok"), qPrintable(reply));
        QVERIFY(doc.scene().camera.channel(Channel::ScaleX).hasKey(30 - 1));
        QVERIFY(say("wp_get", "what", "cam").contains("keys 1"));

        // A script that fails leaves the camera as it was.
        const QTransform was = doc.scene().cameraMatrixAt(20);
        const int steps = doc.undoStack()->index();
        reply = run(QStringLiteral("cam look 100 100 300\ncam follow 999999"));
        QVERIFY2(!reply.startsWith("ok"), qPrintable(reply));
        QCOMPARE(doc.scene().cameraMatrixAt(20), was);
        QCOMPARE(doc.undoStack()->index(), steps);
    }

    void retimingAndResamplingTakeTheCamerasAlong()
    {
        Document doc;
        doc.setSceneSettings(1920, 1080, 24, 48, Qt::white);
        cameras::add(doc, 24);
        follow(doc, [](CameraFollow &f) {
            f.target = CameraFollow::Target::Points;
            f.points = { { 10, QPointF(100, 40) } };
        });
        QCOMPARE(timing::retime(doc, 96, 24), QString());
        QCOMPARE(doc.scene().rig.cuts.keys(), QList<int> { 48 });
        QCOMPARE(doc.scene().rig.follow.points.keys(), QList<int> { 20 });
        QCOMPARE(canvasSize::resample(doc, 960, {}), QString());
        QCOMPARE(doc.scene().rig.follow.points.value(20), QPointF(50, 20));
        doc.undoStack()->undo();
        doc.undoStack()->undo();
        QCOMPARE(doc.scene().rig.cuts.keys(), QList<int> { 24 });
        QCOMPARE(doc.scene().rig.follow.points.value(10), QPointF(100, 40));
    }

    void clickingMarksWhatToFollow()
    {
        Desk d;
        d.tool->setPicking(true);
        d.drag(d.onStage({ 300, 100 }), d.onStage({ 300, 100 }));
        d.doc.setCurrentFrame(20);
        d.drag(d.onStage({ 500, 200 }), d.onStage({ 700, 300 }));
        const CameraFollow &f = d.doc.scene().rig.follow;
        QVERIFY(f.target == CameraFollow::Target::Points);
        QCOMPARE(f.points.size(), 2);
        QVERIFY(close(f.points.value(0).x(), 300, 2));
        QVERIFY(close(f.points.value(20).x(), 600, 2)); // The middle of the box
        QVERIFY(close(f.box.width(), 200, 2));
        QCOMPARE(d.doc.undoStack()->count(), 2);
        d.tool->setPicking(false);
        // Dragging the followed frame composes it instead of keying it.
        const double x = lookAt(d.doc, 20).x();
        d.drag(d.onStage({ x, 500 }), d.onStage({ x + 100, 500 }));
        QVERIFY(close(lookAt(d.doc, 20).x(), x + 100, 2));
        QVERIFY(!d.doc.scene().camera.isAnimated()
            || !d.doc.scene().camera.channel(Channel::PosX).isAnimated());
    }
};


QTEST_MAIN(TestCamera)
#include "tst_camera.moc"
