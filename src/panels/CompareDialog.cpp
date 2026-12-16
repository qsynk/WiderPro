#include "panels/CompareDialog.h"

#include "app/CommandRegistry.h"
#include "core/Document.h"
#include "io/ProjectIO.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QMainWindow>
#include <QMessageBox>
#include <QSlider>
#include <QSpinBox>
#include <QVBoxLayout>

namespace wp {

CompareDialog::CompareDialog(Document *doc, QWidget *parent)
    : QDialog(parent)
    , m_doc(doc)
{
    setWindowTitle(tr("Compare Versions"));
    resize(900, 600);
}

CompareDialog *CompareDialog::forDrawings(
    Document *doc, const QString &a, const QString &b, QWidget *parent)
{
    auto *d = new CompareDialog(doc, parent);
    d->m_layer = doc->currentLayerUid();
    d->m_nameA = a;
    d->m_nameB = b;
    d->m_frame = doc->currentFrame();
    d->build();
    return d;
}

CompareDialog *CompareDialog::forFile(Document *doc, std::unique_ptr<Scene> other, QWidget *parent)
{
    auto *d = new CompareDialog(doc, parent);
    d->m_other = std::move(other);
    d->m_frame = doc->currentFrame();
    d->build();
    return d;
}

CompareTake CompareDialog::takeA() const
{
    CompareTake t;
    t.scene = &m_doc->scene();
    t.frame = m_frame;
    if (!m_other) {
        t.layer = m_layer;
        t.drawing = m_nameA;
    }
    return t;
}

CompareTake CompareDialog::takeB() const
{
    CompareTake t;
    if (m_other) {
        t.scene = m_other.get();
        t.frame = std::min(m_frame, m_other->frameCount - 1);
    } else {
        t.scene = &m_doc->scene();
        t.frame = m_frame;
        t.layer = m_layer;
        t.drawing = m_nameB;
    }
    return t;
}

void CompareDialog::build()
{
    auto *v = new QVBoxLayout(this);
    auto *bar = new QHBoxLayout;
    m_mode = new QComboBox(this);
    m_mode->addItems({ tr("Overlay"), tr("Difference"), tr("Side by side") });
    connect(m_mode, &QComboBox::currentIndexChanged, this,
        [this](int i) { setMode(CompareOptions::Mode(i)); });
    bar->addWidget(m_mode);
    bar->addWidget(new QLabel(tr("Opacity of B"), this));
    m_opacity = new QSlider(Qt::Horizontal, this);
    m_opacity->setRange(0, 100);
    m_opacity->setValue(50);
    connect(m_opacity, &QSlider::valueChanged, this, [this](int p) { setOpacity(p / 100.0); });
    bar->addWidget(m_opacity, 1);
    bar->addWidget(new QLabel(tr("Frame"), this));
    m_frameSpin = new QSpinBox(this);
    m_frameSpin->setRange(1, std::max(1, m_doc->scene().frameCount));
    m_frameSpin->setValue(m_frame + 1);
    connect(m_frameSpin, &QSpinBox::valueChanged, this, [this](int f) { setFrame(f - 1); });
    m_frameSpin->setEnabled(m_other != nullptr);
    bar->addWidget(m_frameSpin);
    v->addLayout(bar);
    m_view = new QLabel(this);
    m_view->setAlignment(Qt::AlignCenter);
    m_view->setMinimumSize(320, 200);
    v->addWidget(m_view, 1);
    m_info = new QLabel(this);
    v->addWidget(m_info);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    v->addWidget(buttons);
    refresh();
}

void CompareDialog::setMode(CompareOptions::Mode mode)
{
    m_options.mode = mode;
    if (m_mode && m_mode->currentIndex() != int(mode))
        m_mode->setCurrentIndex(int(mode));
    refresh();
}

void CompareDialog::setOpacity(double opacity)
{
    m_options.opacity = opacity;
    refresh();
}

void CompareDialog::setFrame(int frame)
{
    m_frame = std::max(0, frame);
    refresh();
}

void CompareDialog::refresh()
{
    const QRectF cam = m_doc->scene().cameraRect();
    const int w = 640;
    const QSize size(w, std::max(1, int(w * cam.height() / std::max(1.0, cam.width()))));
    const QImage a = renderTake(takeA(), size);
    const QImage b = renderTake(takeB(), size);
    m_result = compareImages(a, b, m_options);
    const DifferenceStats s = imageDifference(a, b);
    if (m_view) {
        m_view->setPixmap(QPixmap::fromImage(m_result).scaled(
            m_view->size(), Qt::KeepAspectRatio, Qt::SmoothTransformation));
        m_info->setText(tr("%1% of the pixels differ").arg(s.ratio() * 100.0, 0, 'f', 1));
    }
}

} // namespace wp

// ---- Commands -------------------------------------------------------------------
WP_REGISTER_COMMAND({ "timeline.compareDrawings",
    QT_TRANSLATE_NOOP("wp::Commands", "Compare Drawings..."), "Timeline", 460, {},
    [](const wp::AppContext &c) {
        const wp::Layer *l = c.doc->currentLayer();
        if (!l || !l->isDrawingLayer())
            return;
        const QStringList names = l->drawingNames();
        if (names.size() < 2)
            return;
        const QString a = l->drawingNameAt(c.doc->currentFrame());
        bool ok = false;
        QStringList others = names;
        others.removeAll(a);
        const QString b = QInputDialog::getItem(c.window, QObject::tr("Compare Drawings"),
            QObject::tr("Compare the drawing at the playhead with:"), others, 0, false, &ok);
        if (!ok)
            return;
        auto *dlg = wp::CompareDialog::forDrawings(
            c.doc, a.isEmpty() ? names.first() : a, b, c.window);
        dlg->setAttribute(Qt::WA_DeleteOnClose);
        dlg->show();
    },
    [](const wp::AppContext &c) {
        const wp::Layer *l = c.doc ? c.doc->currentLayer() : nullptr;
        return l && l->isDrawingLayer() && l->drawings.size() >= 2;
    } })

WP_REGISTER_COMMAND({ "file.compareVersion",
    QT_TRANSLATE_NOOP("wp::Commands", "Compare with Another Project..."), "Timeline", 461, {},
    [](const wp::AppContext &c) {
        const QString path = QFileDialog::getOpenFileName(c.window,
            QObject::tr("Compare with Project"), {}, QObject::tr("WiderPro projects (*.wpro)"));
        if (path.isEmpty())
            return;
        QString error;
        std::unique_ptr<wp::Scene> other = wp::io::loadScene(path, &error);
        if (!other) {
            QMessageBox::warning(c.window, QObject::tr("Compare with Project"), error);
            return;
        }
        auto *dlg = wp::CompareDialog::forFile(c.doc, std::move(other), c.window);
        dlg->setAttribute(Qt::WA_DeleteOnClose);
        dlg->show();
    } })
