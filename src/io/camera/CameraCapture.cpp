#include "io/camera/CameraCapture.h"

#include "core/Document.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPixmap>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTimer>
#include <QTransform>
#include <QVBoxLayout>

#include <algorithm>

namespace wp::io {

CameraCapture::CameraCapture(Document &doc, CameraSource &source, QWidget *parent)
    : QDialog(parent)
    , m_doc(doc)
    , m_source(source)
    , m_layer(doc.currentLayerUid())
    , m_frame(doc.currentFrame())
{
    setWindowTitle(tr("Camera Line Test"));
    const auto &cells = doc.cellSelection();
    if (!cells.isEmpty() && cells.layers.size() == 1 && cells.layers.first() == m_layer)
        m_frame = cells.from;
    auto *layout = new QVBoxLayout(this);
    auto *row = new QHBoxLayout;
    m_inputs = new QComboBox(this);
    m_inputs->setAccessibleName(tr("Camera"));
    m_refresh = new QPushButton(tr("Refresh"), this);
    row->addWidget(m_inputs, 1);
    row->addWidget(m_refresh);
    layout->addLayout(row);
    m_preview = new QLabel(this);
    m_preview->setMinimumSize(480, 300);
    m_preview->setAlignment(Qt::AlignCenter);
    m_preview->setTextFormat(Qt::PlainText);
    m_preview->setWordWrap(true);
    m_preview->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
    layout->addWidget(m_preview, 1);
    m_target = new QLabel(this);
    m_target->setTextFormat(Qt::PlainText);
    m_target->setWordWrap(true);
    layout->addWidget(m_target);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    m_capture = buttons->addButton(tr("Capture && Advance"), QDialogButtonBox::ActionRole);
    m_capture->setObjectName("cameraCapture");
    m_capture->setDefault(true);
    layout->addWidget(buttons);
    m_timer = new QTimer(this);
    connect(m_timer, &QTimer::timeout, this, &CameraCapture::updatePreview);
    connect(m_inputs, &QComboBox::currentIndexChanged, this, &CameraCapture::select);
    connect(m_refresh, &QPushButton::clicked, this, &CameraCapture::refresh);
    connect(m_capture, &QPushButton::clicked, this, &CameraCapture::capture);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(&doc, &Document::documentReset, this, &CameraCapture::reject);
    updateTarget();
}

CameraCapture::~CameraCapture()
{
    if (m_timer->isActive())
        m_source.stop();
}

void CameraCapture::showEvent(QShowEvent *event)
{
    QDialog::showEvent(event);
    m_inputs->setEnabled(false);
    m_refresh->setEnabled(false);
    m_preview->setText(tr("Checking camera access…"));
    const int session = ++m_session;
    m_source.requestAccess(this, [this, session](bool granted) {
        if (session != m_session)
            return;
        if (!granted) {
            stop(tr("Camera access denied. Check your system privacy settings."));
            return;
        }
        m_inputs->setEnabled(true);
        m_refresh->setEnabled(true);
        refresh();
    });
}

void CameraCapture::hideEvent(QHideEvent *event)
{
    ++m_session;
    m_inputs->setEnabled(false);
    m_refresh->setEnabled(false);
    stop({});
    QDialog::hideEvent(event);
}

void CameraCapture::stop(const QString &message)
{
    m_timer->stop();
    m_source.stop();
    m_image = {};
    m_capture->setEnabled(false);
    m_preview->setText(message);
}

void CameraCapture::refresh()
{
    const QByteArray previous = m_inputs->currentData().toByteArray();
    const QSignalBlocker block(m_inputs);
    m_inputs->clear();
    for (const auto &input : m_source.inputs())
        m_inputs->addItem(tr("%1. %2").arg(m_inputs->count() + 1).arg(input.name), input.id);
    const int index = m_inputs->findData(previous);
    if (index >= 0)
        m_inputs->setCurrentIndex(index);
    select(m_inputs->currentIndex());
}

void CameraCapture::select(int index)
{
    if (!m_inputs->isEnabled())
        return;
    stop(index < 0 ? tr("No camera found. Connect a webcam and click Refresh.")
                   : tr("Waiting for a camera frame…"));
    if (index < 0)
        return;
    const QString error = m_source.start(m_inputs->itemData(index).toByteArray());
    if (!error.isEmpty()) {
        stop(error);
        return;
    }
    m_age.start();
    m_timer->start(66);
}

void CameraCapture::updatePreview()
{
    const auto frame = m_source.poll();
    if (!frame.error.isEmpty()) {
        stop(frame.error);
        return;
    }
    if (frame.image.isNull()) {
        if (m_age.elapsed() > 5000)
            stop(tr("Camera stopped sending frames. Click Refresh to retry."));
        return;
    }
    m_age.restart();
    m_image = frame.image.transformed(QTransform().rotate(frame.clockwise));
    if (frame.mirrored)
        m_image = m_image.mirrored(true, false);
    m_preview->setPixmap(QPixmap::fromImage(m_image.scaled(m_preview->size(),
        Qt::KeepAspectRatio, Qt::SmoothTransformation)));
    updateTarget();
}

QString CameraCapture::targetError() const
{
    const auto *layer = m_doc.layer(m_layer);
    if (!layer || m_layer != m_doc.currentLayerUid())
        return tr("Target changed. Reopen capture on the desired layer.");
    QString why;
    if (!m_doc.canEditCurrentLayer(&why))
        return why;
    if (m_doc.editingMask() || m_doc.currentSubLayer() || layer->lockAlpha
        || layer->selectionStore || !layer->fileSource.isEmpty()
        || layer->artMode[int(ArtLayer::Colour)] != ArtMode::Bitmap)
        return tr("Choose an unlocked bitmap Colour layer outside mask or sub-layer editing.");
    if (m_frame < 0 || m_frame >= m_doc.scene().frameCount || m_frame >= layer->exposure.size())
        return tr("End of scene. Add frames to continue.");
    if (!layer->exposure.at(m_frame).isEmpty())
        return tr("This cell is occupied. Select an empty cell to continue.");
    return {};
}

void CameraCapture::updateTarget()
{
    const auto *layer = m_doc.layer(m_layer);
    const auto error = targetError();
    m_target->setText(tr("%1 · Frame %2 — %3").arg(layer ? layer->name : QString())
        .arg(m_frame + 1).arg(error.isEmpty() ? tr("Captures advance one frame.") : error));
    m_capture->setEnabled(error.isEmpty() && !m_image.isNull());
}

void CameraCapture::capture()
{
    if (!m_timer->isActive())
        return;
    // A backend may still have the last frame buffered after unplugging.
    const auto inputs = m_source.inputs();
    const auto id = m_inputs->currentData().toByteArray();
    if (std::none_of(inputs.cbegin(), inputs.cend(),
            [&id](const CameraInput &input) { return input.id == id; })) {
        stop(tr("Camera disconnected. Click Refresh to retry."));
        return;
    }
    updatePreview();
    updateTarget();
    if (!m_capture->isEnabled())
        return;

    Drawing drawing;
    const auto *layer = m_doc.layer(m_layer);
    drawing.name = layer->nextDrawingName();
    // Don't make a dangling exposure elsewhere resolve to this new drawing.
    while (layer->exposure.contains(drawing.name) || layer->findDrawing(drawing.name))
        drawing.name += QLatin1Char('_');
    auto &bitmap = drawing.layer(ArtLayer::Colour).bitmap;
    bitmap.image = m_image.convertToFormat(QImage::Format_ARGB32_Premultiplied).copy();
    if (bitmap.image.isNull()) {
        stop(tr("Could not copy the camera image."));
        return;
    }
    const auto camera = m_doc.scene().cameraRect();
    bitmap.scale = std::min(camera.width() / bitmap.image.width(),
        camera.height() / bitmap.image.height());
    bitmap.origin = QPointF(-bitmap.image.width() * bitmap.scale / 2,
        -bitmap.image.height() * bitmap.scale / 2);

    const auto text = tr("Capture Camera Frame");
    m_doc.beginMacro(text);
    m_doc.setDrawing(m_layer, drawing, text);
    m_doc.exposeDrawing(m_layer, m_frame, m_frame, drawing.name);
    m_doc.endMacro();

    ++m_frame;
    const int next = std::min(m_frame, m_doc.scene().frameCount - 1);
    m_doc.setCurrentLayer(m_layer);
    m_doc.setCurrentFrame(next);
    m_doc.setCellSelection({ { m_layer }, next, next });
    m_image = {}; // Require a fresh camera frame before the next shot.
    updateTarget();
}

} // namespace wp::io
