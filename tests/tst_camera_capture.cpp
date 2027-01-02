#include "app/CommandRegistry.h"
#include "core/Document.h"
#include "io/camera/CameraCapture.h"

#include <QComboBox>
#include <QLabel>
#include <QPushButton>
#include <QTest>

#include <algorithm>
#include <utility>

using namespace wp;
using namespace wp::io;

namespace {

class SimulatedCamera final : public CameraSource {
public:
    QList<CameraInput> devices { { "a", "Webcam" }, { "b", "Webcam" } };
    int requests = 0;
    int starts = 0;
    int releases = 0;
    QByteArray active;
    CameraFrame pending;
    std::function<void(bool)> permission;
    bool defer = false;
    bool denied = false;

    void requestAccess(QObject *, std::function<void(bool)> result) override
    {
        ++requests;
        if (defer)
            permission = result;
        else
            result(!denied);
    }
    QList<CameraInput> inputs() const override { return devices; }
    QString start(const QByteArray &id) override
    {
        ++starts;
        active = id;
        return {};
    }
    CameraFrame poll() override { return std::exchange(pending, CameraFrame()); }
    void stop() override
    {
        if (!active.isEmpty())
            ++releases;
        active.clear();
        pending = {};
    }
    void send(QColor color = Qt::red)
    {
        pending.image = QImage(8, 6, QImage::Format_RGB32);
        pending.image.fill(color);
    }
};

QPushButton *shutter(CameraCapture &dialog)
{
    return dialog.findChild<QPushButton *>("cameraCapture");
}

} // namespace

class CameraCaptureTest : public QObject {
    Q_OBJECT
private slots:
    void backendRegistration()
    {
        // Release packages must include the real command. Unit tests below
        // exercise the dialog with a simulated device even in camera-free builds.
        if (qEnvironmentVariableIsSet("WP_REQUIRE_CAMERA")) {
            const auto commands = CommandRegistry::commands();
            QVERIFY(std::any_of(commands.cbegin(), commands.cend(), [](const CommandInfo &c) {
                return c.id == QStringLiteral("timesheet.cameraCapture");
            }));
        }
    }

    void noDeviceOrPermission()
    {
        Document doc;
        SimulatedCamera camera;
        CameraCapture dialog(doc, camera);
        QCOMPARE(camera.requests, 0);
        camera.devices.clear();
        dialog.show();
        QCOMPARE(camera.requests, 1);
        QCOMPARE(camera.starts, 0);
        QVERIFY(!shutter(dialog)->isEnabled());
        dialog.reject();

        camera.devices.append(CameraInput { "a", "Webcam" });
        camera.denied = true;
        dialog.show();
        QCOMPARE(camera.starts, 0);
        dialog.close();
        camera.denied = false;
        camera.defer = true;
        dialog.show();
        dialog.reject();
        camera.permission(true); // Late reply after cancellation.
        QCOMPARE(camera.starts, 0);
        QCOMPARE(doc.undoStack()->count(), 0);
    }

    void switchDisconnectAndCancel()
    {
        Document doc;
        SimulatedCamera camera;
        CameraCapture dialog(doc, camera);
        dialog.show();
        QCOMPARE(camera.active, QByteArray("a"));
        camera.send();
        QTRY_VERIFY(shutter(dialog)->isEnabled());
        dialog.findChild<QComboBox *>()->setCurrentIndex(1);
        QCOMPARE(camera.releases, 1);
        QCOMPARE(camera.active, QByteArray("b"));
        QVERIFY(!shutter(dialog)->isEnabled());
        camera.send();
        QTRY_VERIFY(shutter(dialog)->isEnabled());
        camera.pending.error = "Disconnected";
        shutter(dialog)->click(); // Lost between the preview and shutter.
        QVERIFY(!shutter(dialog)->isEnabled());
        QCOMPARE(camera.releases, 2);
        dialog.reject();
        dialog.show();
        camera.send();
        QTRY_VERIFY(shutter(dialog)->isEnabled());
        QTest::keyClick(&dialog, Qt::Key_Escape);
        QCOMPARE(camera.releases, 3);
        QVERIFY(camera.active.isEmpty());
        QVERIFY(doc.currentLayer()->drawings.empty());
        QCOMPARE(doc.undoStack()->count(), 0);
    }

    void unplugWithBufferedFrame()
    {
        Document doc;
        SimulatedCamera camera;
        CameraCapture dialog(doc, camera);
        dialog.show();
        camera.send();
        QTRY_VERIFY(shutter(dialog)->isEnabled());
        camera.devices.removeFirst();
        shutter(dialog)->click();
        QCOMPARE(camera.releases, 1);
        QVERIFY(!shutter(dialog)->isEnabled());
        QCOMPARE(doc.undoStack()->count(), 0);
    }

    void sequentialAndUndo()
    {
        Document doc;
        doc.setSceneSettings(400, 200, 24, 6, Qt::white);
        Layer *layer = doc.currentLayer();
        const auto existing = doc.createDrawing(layer->uid, 4);
        doc.exposeDrawing(layer->uid, 4, 5, existing);
        const auto missing = layer->nextDrawingName();
        doc.exposeDrawing(layer->uid, 0, 0, missing);
        doc.setCellSelection({ { layer->uid }, 2, 2 });
        const auto original = layer->exposure;
        const int before = doc.undoStack()->count();
        SimulatedCamera camera;
        CameraCapture dialog(doc, camera);
        dialog.show();
        camera.send();
        QTRY_VERIFY(shutter(dialog)->isEnabled());
        shutter(dialog)->click();
        QCOMPARE(doc.currentFrame(), 3);
        QVERIFY(!layer->findDrawing(missing));
        QVERIFY(doc.cellSelection().contains(layer->uid, 3));
        QCOMPARE(doc.undoStack()->count(), before + 1);
        shutter(dialog)->click(); // No new frame yet.
        QVERIFY(!layer->drawingAt(3));
        camera.send(Qt::blue);
        QTRY_VERIFY(shutter(dialog)->isEnabled());
        shutter(dialog)->click();
        QCOMPARE(doc.currentFrame(), 4);
        QCOMPARE(doc.undoStack()->count(), before + 2);
        const auto &bitmap = layer->drawingAt(2)->layer(ArtLayer::Colour).bitmap;
        QCOMPARE(bitmap.image().pixelColor(0, 0), QColor(Qt::red));
        QCOMPARE(bitmap.scale, 200. / 6);
        QCOMPARE(bitmap.origin, QPointF(-4 * bitmap.scale, -100));
        QCOMPARE(layer->drawingAt(3)->layer(ArtLayer::Colour).bitmap.image().pixelColor(0, 0),
            QColor(Qt::blue));
        camera.send();
        QTRY_VERIFY(camera.pending.image.isNull());
        QVERIFY(!shutter(dialog)->isEnabled());
        QCOMPARE(layer->exposure.at(4), existing);
        QCOMPARE(layer->exposure.at(5), existing);
        dialog.close();
        doc.undoStack()->undo();
        QVERIFY(!layer->drawingAt(3));
        QVERIFY(layer->drawingAt(2));
        doc.undoStack()->undo();
        QCOMPARE(layer->exposure, original);
        QCOMPARE(layer->drawings.size(), size_t(1));
        doc.undoStack()->redo();
        doc.undoStack()->redo();
        QCOMPARE(layer->drawingAt(3)->layer(ArtLayer::Colour).bitmap.image().pixelColor(1, 1),
            QColor(Qt::blue));
    }

    void protectAtShutter()
    {
        Document doc;
        Layer *group = doc.addLayer(LayerType::Group);
        Layer *layer = doc.addLayer(LayerType::Drawing, {}, group->uid);
        doc.setCurrentLayer(layer->uid);
        for (auto *lock : { layer, group }) {
            SimulatedCamera camera;
            CameraCapture dialog(doc, camera);
            dialog.show();
            camera.send();
            QTRY_VERIFY(shutter(dialog)->isEnabled());
            lock->locked = true;
            const int before = doc.undoStack()->count();
            shutter(dialog)->click();
            QVERIFY(layer->drawings.empty());
            QCOMPARE(doc.undoStack()->count(), before);
            lock->locked = false;
        }
    }

    void occupiedAfterPreview()
    {
        Document doc;
        auto *layer = doc.currentLayer();
        SimulatedCamera camera;
        CameraCapture dialog(doc, camera);
        dialog.show();
        camera.send();
        QTRY_VERIFY(shutter(dialog)->isEnabled());
        const auto name = doc.createDrawing(layer->uid, 0);
        auto &art = layer->drawingAt(0)->layer(ArtLayer::Colour).bitmap.edit();
        art = QImage(4, 4, QImage::Format_RGB32);
        art.fill(Qt::yellow);
        const auto before = art.copy();
        const int count = doc.undoStack()->count();
        shutter(dialog)->click();
        QCOMPARE(doc.undoStack()->count(), count);
        QCOMPARE(layer->exposure.at(0), name);
        QCOMPARE(layer->drawingAt(0)->layer(ArtLayer::Colour).bitmap.image(), before);
    }

    void orientationAndLastFrame()
    {
        Document doc;
        doc.setSceneSettings(300, 200, 24, 1, Qt::white);
        SimulatedCamera camera;
        CameraCapture dialog(doc, camera);
        dialog.show();
        QImage image(2, 3, QImage::Format_RGB32);
        image.fill(Qt::black);
        image.setPixelColor(0, 0, Qt::red);
        image.setPixelColor(1, 0, Qt::green);
        image.setPixelColor(0, 2, Qt::blue);
        camera.pending = { image, 90, true, {} };
        QTRY_VERIFY(shutter(dialog)->isEnabled());
        shutter(dialog)->click();
        const auto &saved = doc.currentDrawing()->layer(ArtLayer::Colour).bitmap.image();
        QCOMPARE(saved.size(), QSize(3, 2));
        QCOMPARE(saved.pixelColor(0, 0), QColor(Qt::red));
        QCOMPARE(saved.pixelColor(0, 1), QColor(Qt::green));
        QCOMPARE(saved.pixelColor(2, 0), QColor(Qt::blue));
        camera.send();
        QTRY_VERIFY(camera.pending.image.isNull());
        QVERIFY(!shutter(dialog)->isEnabled());
        QCOMPARE(doc.currentFrame(), 0);
        QCOMPARE(doc.scene().frameCount, 1);
    }
};

QTEST_MAIN(CameraCaptureTest)
#include "tst_camera_capture.moc"
