// Colour Model: a colour designation sheet stored in the project, with
// zoom/pan; clicking picks the nearest palette swatch (roadmap G124).

#include "app/Theme.h"
#include "core/Document.h"
#include "io/import/ImageImport.h"
#include "panels/PanelRegistry.h"
#include "panels/colourmodel/ColourModelOps.h"

#include <QComboBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QSpinBox>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>

namespace wp {

namespace {

class ModelView : public QWidget {
    Q_OBJECT

public:
    explicit ModelView(QWidget *parent)
        : QWidget(parent)
    {
        setMinimumSize(120, 120);
        setCursor(Qt::CrossCursor);
    }
    void setImage(const QImage &img)
    {
        m_image = img;
        fit();
    }
    void fit()
    {
        if (!m_image.isNull() && width() > 1 && height() > 1)
            m_zoom = std::min(double(width()) / m_image.width(), double(height()) / m_image.height()) * 0.95;
        else
            m_zoom = 1;
        m_pan = {};
        update();
    }
    QPointF viewToImage(const QPointF &v) const
    {
        const QPointF d = v - QPointF(width() / 2.0, height() / 2.0) - m_pan;
        return QPointF(m_image.width() / 2.0, m_image.height() / 2.0) + d / m_zoom;
    }

signals:
    void picked(const QPointF &imagePos);

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.fillRect(rect(), Theme::colors().base);
        if (m_image.isNull()) {
            p.setPen(Theme::colors().textDim);
            p.drawText(rect().adjusted(12, 12, -12, -12), Qt::AlignCenter | Qt::TextWordWrap,
                tr("Load a colour model sheet. Click a colour to pick the nearest palette swatch."));
            return;
        }
        p.setRenderHint(QPainter::SmoothPixmapTransform, m_zoom < 1.0);
        p.translate(QPointF(width() / 2.0, height() / 2.0) + m_pan);
        p.scale(m_zoom, m_zoom);
        p.drawImage(QPointF(-m_image.width() / 2.0, -m_image.height() / 2.0), m_image);
    }
    void wheelEvent(QWheelEvent *e) override
    {
        if (m_image.isNull())
            return;
        const double f = std::pow(1.0015, e->angleDelta().y());
        const QPointF anchor = viewToImage(e->position());
        m_zoom = std::clamp(m_zoom * f, 0.02, 64.0);
        const QPointF d = (anchor - QPointF(m_image.width() / 2.0, m_image.height() / 2.0)) * m_zoom;
        m_pan = e->position() - QPointF(width() / 2.0, height() / 2.0) - d;
        update();
        e->accept();
    }
    void mousePressEvent(QMouseEvent *e) override
    {
        m_last = m_start = e->position();
        m_moved = false;
        m_panning = e->button() == Qt::MiddleButton || e->button() == Qt::RightButton
            || (e->modifiers() & Qt::ShiftModifier);
        m_pressed = true;
    }
    void mouseMoveEvent(QMouseEvent *e) override
    {
        if (!m_pressed)
            return;
        if ((e->position() - m_start).manhattanLength() > 4)
            m_moved = true;
        if (m_panning || m_moved) {
            m_pan += e->position() - m_last; // Dragging pans; a click picks
            update();
        }
        m_last = e->position();
    }
    void mouseReleaseEvent(QMouseEvent *e) override
    {
        if (m_pressed && !m_moved && !m_panning && e->button() == Qt::LeftButton
            && !m_image.isNull())
            emit picked(viewToImage(e->position()));
        m_pressed = false;
    }
    void resizeEvent(QResizeEvent *) override
    {
        if (!m_sized) {
            m_sized = true;
            fit();
        }
    }

private:
    QImage m_image;
    double m_zoom = 1;
    QPointF m_pan, m_last, m_start;
    bool m_pressed = false, m_moved = false, m_panning = false, m_sized = false;
};

class ColourModelPanel : public QWidget {
    Q_OBJECT

public:
    ColourModelPanel(const AppContext &ctx, QWidget *parent)
        : QWidget(parent)
        , m_doc(ctx.doc)
    {
        auto *v = new QVBoxLayout(this);
        v->setContentsMargins(6, 6, 6, 6);
        auto *row = new QHBoxLayout;
        auto *load = new QPushButton(tr("Load..."), this);
        auto *remove = new QPushButton(tr("Remove"), this);
        auto *fit = new QPushButton(tr("Fit"), this);
        row->addWidget(load);
        row->addWidget(remove);
        row->addWidget(fit);
        row->addStretch(1);
        v->addLayout(row);
        m_view = new ModelView(this);
        v->addWidget(m_view, 1);
        m_status = new QLabel(this);
        m_status->setProperty("dim", true);
        v->addWidget(m_status);
        auto *row2 = new QHBoxLayout;
        m_method = new QComboBox(this);
        m_method->addItem(tr("K-means"), int(colourmodel::Method::KMeans));
        m_method->addItem(tr("Unique colours"), int(colourmodel::Method::UniqueColours));
        m_count = new QSpinBox(this);
        m_count->setRange(2, colourmodel::kMaxModelColours);
        m_count->setValue(16);
        auto *create = new QPushButton(tr("Create Palette from Model"), this);
        row2->addWidget(m_method);
        row2->addWidget(m_count);
        row2->addWidget(create);
        v->addLayout(row2);

        connect(load, &QPushButton::clicked, this, &ColourModelPanel::loadImage);
        connect(remove, &QPushButton::clicked, this,
            [this]() { m_doc->setColourModel(ColourModel()); });
        connect(fit, &QPushButton::clicked, m_view, &ModelView::fit);
        connect(create, &QPushButton::clicked, this, [this]() {
            const Uid uid = colourmodel::createPaletteFromModel(*m_doc,
                colourmodel::Method(m_method->currentData().toInt()), m_count->value(),
                m_doc->scene().colourModel.name);
            m_status->setText(uid ? tr("Palette created.") : tr("Load a colour model first."));
        });
        connect(m_view, &ModelView::picked, this, [this](const QPointF &pos) {
            double dist = 0;
            const ColorId id = colourmodel::pickFromModel(*m_doc, pos, &dist);
            if (!id) {
                m_status->setText(tr("Nothing to pick here."));
                return;
            }
            const Swatch *s = m_doc->scene().palettes.resolve(id);
            m_status->setText(tr("Picked %1").arg(s ? s->name : QString()));
        });
        connect(m_doc, &Document::colourModelChanged, this, &ColourModelPanel::refresh);
        connect(m_doc, &Document::documentReset, this, &ColourModelPanel::refresh);
        refresh();
    }

private:
    void refresh()
    {
        m_view->setImage(m_doc->scene().colourModel.image);
        if (m_doc->scene().colourModel.isEmpty())
            m_status->setText({});
    }
    void loadImage()
    {
        const QString path = QFileDialog::getOpenFileName(this, tr("Load Colour Model"), QString(),
            io::imageFileFilter());
        if (path.isEmpty())
            return;
        QString err;
        const QImage img = io::loadImageFile(path, QSize(2048, 2048), &err);
        if (img.isNull()) {
            m_status->setText(err.isEmpty() ? tr("The image could not be loaded.") : err);
            return;
        }
        ColourModel m;
        m.image = img.convertToFormat(QImage::Format_ARGB32_Premultiplied);
        m.name = QFileInfo(path).completeBaseName();
        m_doc->setColourModel(m);
    }

    Document *m_doc;
    ModelView *m_view = nullptr;
    QLabel *m_status = nullptr;
    QComboBox *m_method = nullptr;
    QSpinBox *m_count = nullptr;
};

} // namespace

WP_REGISTER_PANEL({ "colourModel", QT_TRANSLATE_NOOP("wp::Panels", "Colour Model"),
    Qt::RightDockWidgetArea, false, 60, "right-bottom",
    [](const AppContext &ctx, QWidget *parent) -> QWidget * {
        return new ColourModelPanel(ctx, parent);
    } })

} // namespace wp

#include "ColourModelPanel.moc"
