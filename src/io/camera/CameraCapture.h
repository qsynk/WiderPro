#pragma once

#include "core/Types.h"

#include <QDialog>
#include <QElapsedTimer>
#include <QImage>
#include <QList>

#include <functional>

class QComboBox;
class QLabel;
class QPushButton;
class QTimer;

namespace wp {
class Document;
}

namespace wp::io {

struct CameraInput {
    QByteArray id;
    QString name;
};

struct CameraFrame {
    QImage image; // Null when there is no new frame.
    int clockwise = 0;
    bool mirrored = false; // Horizontal, after rotation.
    QString error;
};

// Pull the latest preview frame only. Never queue a backlog of camera buffers.
class CameraSource {
public:
    virtual ~CameraSource() = default;
    virtual void requestAccess(QObject *context, std::function<void(bool)> result) = 0;
    virtual QList<CameraInput> inputs() const = 0;
    virtual QString start(const QByteArray &id) = 0;
    virtual CameraFrame poll() = 0;
    virtual void stop() = 0;
};

class CameraCapture final : public QDialog {
public:
    CameraCapture(Document &doc, CameraSource &source, QWidget *parent = nullptr);
    ~CameraCapture() override;

protected:
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;

private:
    void refresh();
    void select(int index);
    void updatePreview();
    void capture();
    void stop(const QString &message);
    QString targetError() const;
    void updateTarget();

    Document &m_doc;
    CameraSource &m_source;
    Uid m_layer;
    int m_frame;
    QComboBox *m_inputs;
    QPushButton *m_refresh;
    QPushButton *m_capture;
    QLabel *m_preview;
    QLabel *m_target;
    QTimer *m_timer;
    QElapsedTimer m_age;
    QImage m_image;
    int m_session = 0;
};

} // namespace wp::io
