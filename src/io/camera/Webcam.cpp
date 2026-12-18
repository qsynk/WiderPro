#include "io/camera/CameraCapture.h"

#ifdef QT_MULTIMEDIA_LIB

#include "app/CommandRegistry.h"
#include "app/PlaybackController.h"
#include "core/Document.h"

#include <QApplication>
#include <QCamera>
#include <QCameraDevice>
#include <QMainWindow>
#include <QMediaCaptureSession>
#include <QMediaDevices>
#if QT_CONFIG(permissions)
#include <QPermissions>
#endif
#include <QVideoFrame>
#include <QVideoSink>

#include <memory>

namespace wp::io {
namespace {

class Webcam final : public CameraSource {
public:
    void requestAccess(QObject *context, std::function<void(bool)> result) override
    {
#if QT_CONFIG(permissions)
        const QCameraPermission permission;
        const auto status = qApp->checkPermission(permission);
        if (status == Qt::PermissionStatus::Undetermined) {
            qApp->requestPermission(permission, context, [result](const QPermission &reply) {
                result(reply.status() == Qt::PermissionStatus::Granted);
            });
        } else {
            result(status == Qt::PermissionStatus::Granted);
        }
#else
        result(true);
#endif
    }

    QList<CameraInput> inputs() const override
    {
        QList<CameraInput> list;
        for (const auto &device : QMediaDevices::videoInputs())
            list.append(CameraInput { device.id(), device.description() });
        return list;
    }

    QString start(const QByteArray &id) override
    {
        for (const auto &device : QMediaDevices::videoInputs()) {
            if (device.id() != id)
                continue;
            m_camera = std::make_unique<QCamera>(device);
            m_sink = std::make_unique<QVideoSink>();
            m_session = std::make_unique<QMediaCaptureSession>();
            m_session->setCamera(m_camera.get());
            m_session->setVideoSink(m_sink.get());
            m_camera->start();
            return {};
        }
        return QObject::tr("Camera disconnected. Click Refresh to retry.");
    }

    CameraFrame poll() override
    {
        CameraFrame frame;
        if (m_camera->error() != QCamera::NoError) {
            frame.error = QObject::tr("Camera error: %1").arg(m_camera->errorString());
            return frame;
        }
        if (!m_camera->isActive()) {
            if (m_previous.isValid())
                frame.error = QObject::tr("Camera stopped. Click Refresh to retry.");
            return frame;
        }
        const QVideoFrame current = m_sink->videoFrame();
        if (!current.isValid() || current == m_previous)
            return frame;
        m_previous = current;
        // Qt 6.8 toImage() applies the surface transform. Presentation rotation
        // and mirroring are separate, applied in that order by the dialog.
        frame.image = current.toImage();
        frame.clockwise = int(current.rotation());
        frame.mirrored = current.mirrored();
        if (frame.image.isNull())
            frame.error = QObject::tr("Cannot read this camera's video format.");
        return frame;
    }

    void stop() override
    {
        m_previous = {};
        if (m_camera)
            m_camera->stop();
        m_session.reset();
        m_sink.reset();
        m_camera.reset();
    }

private:
    std::unique_ptr<QCamera> m_camera;
    std::unique_ptr<QVideoSink> m_sink;
    std::unique_ptr<QMediaCaptureSession> m_session;
    QVideoFrame m_previous;
};

void openCapture(const AppContext &ctx)
{
    if (!ctx.doc)
        return;
    if (ctx.playback)
        ctx.playback->stop();
    Webcam webcam;
    CameraCapture dialog(*ctx.doc, webcam, ctx.window);
    dialog.exec();
}

} // namespace

WP_REGISTER_COMMAND({ "timesheet.cameraCapture",
    QT_TRANSLATE_NOOP("wp::Commands", "Camera Line Test..."), "Timeline", 725, {},
    openCapture, {}, {}, "actions/import" })

} // namespace wp::io

#endif // QT_MULTIMEDIA_LIB
