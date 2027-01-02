#include "app/shell/CanvasFrame.h"
#include "tools/symbols/SymbolBar.h"
#include "app/shell/SelectionBar.h"

#include "app/Theme.h"
#include "canvas/CanvasView.h"
#include "core/Document.h"
#include "core/Scene.h"
#include "widgets/OptionsForm.h"
#include "widgets/kit/InlineEdit.h"
#include "widgets/kit/Kit.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QMouseEvent>
#include <QPainter>
#include <QVBoxLayout>

#include <cmath>

namespace wp {

// ---- StatusPill ----------------------------------------------------------------------

StatusPill::StatusPill(Document *doc, CanvasView *canvas, QWidget *parent)
    : QWidget(parent)
    , m_doc(doc)
    , m_canvas(canvas)
{
    setObjectName(QStringLiteral("statusPill"));
    setAttribute(Qt::WA_NoMousePropagation);
    setCursor(Qt::ArrowCursor);
    auto *h = new QHBoxLayout(this);
    h->setContentsMargins(kit::px(10), 1, kit::px(4), 1);
    h->setSpacing(kit::px(8));
    auto label = [&](const QString &tip, Qt::CursorShape cursor) {
        auto *l = new QLabel(this);
        l->setToolTip(tip);
        l->setCursor(cursor);
        l->installEventFilter(this);
        h->addWidget(l);
        return l;
    };
    m_art = label(tr("The part of the drawing you draw on. Click to change it."),
        Qt::PointingHandCursor);
    m_onion = new kit::IconButton(QStringLiteral("actions/onion-skin"), tr("Onion Skin"), this);
    m_onion->setExtent(24);
    m_onion->setCheckable(true);
    h->addWidget(m_onion);
    m_angle = label(tr("Angle of the view. Drag to turn it, click to set it upright."),
        Qt::SizeHorCursor);
    m_zoom = label(tr("Zoom. Drag to change it, click to type."), Qt::SizeHorCursor);
    m_zoom->setObjectName(QStringLiteral("zoomLabel"));
    m_options = new kit::IconButton(QStringLiteral("shell/options"), tr("View Options"), this);
    m_options->setExtent(24);
    h->addWidget(m_options);

    connect(m_onion, &QToolButton::clicked, this, [this](bool on) {
        OnionSkinSettings s = m_doc->onionSkin();
        s.enabled = on;
        m_doc->setOnionSkin(s);
    });
    connect(m_options, &QToolButton::clicked, this, &StatusPill::openViewOptions);
    connect(canvas, &CanvasView::viewChanged, this, &StatusPill::refresh);
    connect(doc, &Document::currentArtLayerChanged, this, &StatusPill::refresh);
    connect(doc, &Document::currentSubLayerChanged, this, &StatusPill::refresh);
    connect(doc, &Document::currentLayerChanged, this, &StatusPill::refresh);
    connect(doc, &Document::layersChanged, this, &StatusPill::refresh);
    connect(doc, &Document::onionSkinChanged, this, &StatusPill::refresh);
    connect(doc, &Document::documentReset, this, &StatusPill::refresh);
    connect(doc, &Document::projectKindChanged, this, &StatusPill::refresh);
    refresh();
}

QString StatusPill::zoomText() const
{
    return m_zoom->text();
}

QString StatusPill::angleText() const
{
    return m_angle->text();
}

void StatusPill::refresh()
{
    const Layer *l = m_doc->currentLayer();
    QString art;
    if (l && l->isDrawingLayer()) {
        const SubLayerDef *sub = l->subLayer(m_doc->currentSubLayer());
        art = sub ? sub->name : artLayerName(m_doc->currentArtLayer());
    }
    m_art->setText(fontMetrics().elidedText(art, Qt::ElideRight, kit::px(120)));
    m_art->setVisible(!art.isEmpty());
    // Onion skin shows other frames: only what moves has them.
    m_onion->setVisible(m_doc->scene().kind == ProjectKind::Animation);
    m_onion->setChecked(m_doc->onionSkin().enabled);
    m_angle->setText(QStringLiteral("%1\u00b0").arg(std::lround(m_canvas->rotation())));
    m_zoom->setText(QStringLiteral("%1%").arg(std::lround(m_canvas->zoom() * 100)));
    m_zoom->setMinimumWidth(fontMetrics().horizontalAdvance(QStringLiteral("100%")));
    adjustSize();
    if (parentWidget())
        move(parentWidget()->width() - width() - kit::px(10),
            parentWidget()->height() - height() - kit::px(8));
}

void StatusPill::openArtLayers()
{
    if (m_card)
        m_card->deleteLater();
    m_card = new kit::Card(this);
    auto *form = new OptionsForm;
    // Front to back, as they lie on top of each other.
    const QVector<ArtLayer> order { ArtLayer::Overlay, ArtLayer::Line, ArtLayer::Colour,
        ArtLayer::Underlay };
    QStringList names;
    for (ArtLayer a : order)
        names << artLayerName(a);
    form->addButtonRow(QString(), names,
        m_doc->currentSubLayer() ? -1 : int(order.indexOf(m_doc->currentArtLayer())),
        [this, order](int i) { m_doc->setCurrentArtLayer(order.value(i)); });
    form->setMinimumWidth(kit::px(290));
    m_card->setContent(form);
    m_card->openAt(m_art, Qt::TopEdge);
}

void StatusPill::openViewOptions()
{
    if (m_card && m_card->isVisible() && m_card->anchor() == m_options) {
        m_card->dismiss();
        return;
    }
    if (m_card)
        m_card->deleteLater();
    m_card = new kit::Card(this);
    auto *form = new OptionsForm;
    form->setMinimumWidth(kit::px(250));
    auto flag = [&](const QString &name, bool ViewOptions::*field) {
        form->addCheck(name, m_doc->viewOptions().*field, [this, field](bool on) {
            ViewOptions v = m_doc->viewOptions();
            v.*field = on;
            m_doc->setViewOptions(v);
        });
    };
    flag(tr("Light Table"), &ViewOptions::lightTable);
    flag(tr("Grid"), &ViewOptions::showGrid);
    flag(tr("Snap to the Grid"), &ViewOptions::snapToGrid);
    flag(tr("Rulers and Guides"), &ViewOptions::showGuides);
    flag(tr("Snap to Rulers"), &ViewOptions::alignWithGuides);
    flag(tr("Safe Areas"), &ViewOptions::showSafeAreas);
    flag(tr("Camera Frame"), &ViewOptions::showCameraMask);
    flag(tr("Invisible Lines"), &ViewOptions::showInvisibleStrokes);
    form->addCheck(tr("Mirror the View"), m_canvas->isMirrored(),
        [this](bool on) { m_canvas->setMirrored(on); });
    form->addCombo(tr("Check"),
        { tr("Off"), tr("Gaps"), tr("Fills"), tr("Ink"), tr("Paint"), tr("Transparency"),
            tr("Black Background") },
        int(m_doc->viewOptions().checkView), [this](int i) {
            ViewOptions v = m_doc->viewOptions();
            v.checkView = CheckView(i);
            m_doc->setViewOptions(v);
        });
    m_card->setContent(form);
    m_card->openAt(m_options, Qt::TopEdge);
}

void StatusPill::editZoom()
{
    kit::InlineEdit::open(this, m_zoom->geometry().adjusted(-6, 1, 6, -1),
        QString::number(std::lround(m_canvas->zoom() * 100)), [this](const QString &text) {
            bool ok = false;
            const double v = kit::parseNumber(text, &ok, QStringLiteral("%"));
            if (ok && v > 0)
                m_canvas->setZoom(v / 100.0);
            m_canvas->setFocus();
        });
}

bool StatusPill::eventFilter(QObject *watched, QEvent *event)
{
    const auto type = event->type();
    if (type != QEvent::MouseButtonPress && type != QEvent::MouseMove
        && type != QEvent::MouseButtonRelease)
        return QWidget::eventFilter(watched, event);
    auto *e = static_cast<QMouseEvent *>(event);
    const QPoint at = e->globalPosition().toPoint();
    if (type == QEvent::MouseButtonPress && e->button() == Qt::LeftButton) {
        m_press = at;
        m_dragging = false;
        m_dragStart = watched == m_zoom ? m_canvas->zoom() : m_canvas->rotation();
        return true;
    }
    const int dx = at.x() - m_press.x();
    if (type == QEvent::MouseMove && (e->buttons() & Qt::LeftButton) && watched != m_art) {
        if (!m_dragging && std::abs(dx) < 4)
            return true;
        m_dragging = true;
        if (watched == m_zoom)
            m_canvas->setZoom(m_dragStart * std::pow(1.01, dx));
        else
            m_canvas->setRotation(m_dragStart + dx * 0.5);
        return true;
    }
    if (type == QEvent::MouseButtonRelease && e->button() == Qt::LeftButton) {
        if (!m_dragging) {
            if (watched == m_zoom)
                editZoom();
            else if (watched == m_angle)
                m_canvas->resetRotation();
            else
                openArtLayers();
        }
        m_dragging = false;
        return true;
    }
    return QWidget::eventFilter(watched, event);
}

void StatusPill::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    QColor back = kit::card();
    back.setAlpha(235);
    p.setPen(QPen(Theme::colors().border, 1));
    p.setBrush(back);
    const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    p.drawRoundedRect(r, r.height() / 2, r.height() / 2);
}

// ---- CanvasFrame ---------------------------------------------------------------------

CanvasFrame::CanvasFrame(Document *doc, CanvasView *canvas, QWidget *surface, QWidget *parent)
    : QWidget(parent)
    , m_pill(new StatusPill(doc, canvas, this))
    , m_toast(new QLabel(this))
{
    auto *v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    surface->setParent(this);
    v->addWidget(surface);
    m_toast->setObjectName(QStringLiteral("toast"));
    m_toast->setAttribute(Qt::WA_TransparentForMouseEvents);
    m_toast->setTextFormat(Qt::PlainText);
    m_toast->hide();
    m_toastTimer.setSingleShot(true);
    connect(&m_toastTimer, &QTimer::timeout, m_toast, &QWidget::hide);
    m_pill->installEventFilter(this);
    m_pill->raise();
    new SymbolBar(*doc, this);
    new SelectionBar(doc, canvas, this);
}

void CanvasFrame::showMessage(const QString &text, int timeoutMs)
{
    if (text.isEmpty()) {
        m_toast->hide();
        return;
    }
    m_toast->setWordWrap(false);
    m_toast->setText(text);
    m_toast->adjustSize();
    const int most = std::max(kit::px(160), width() - 2 * kit::px(12));
    if (m_toast->width() > most) {
        m_toast->setWordWrap(true);
        m_toast->setFixedWidth(most);
        m_toast->adjustSize();
        m_toast->setMinimumWidth(0);
        m_toast->setMaximumWidth(QWIDGETSIZE_MAX);
    }
    m_toast->show();
    m_toast->raise();
    place();
    m_toastTimer.start(timeoutMs > 0 ? timeoutMs : 6000);
}

QString CanvasFrame::message() const
{
    return m_toast->isHidden() ? QString() : m_toast->text();
}

void CanvasFrame::place()
{
    const int gap = kit::px(10);
    m_pill->move(width() - m_pill->width() - gap, height() - m_pill->height() - kit::px(8));
    m_toast->move(width() - m_toast->width() - gap, gap);
}

void CanvasFrame::resizeEvent(QResizeEvent *)
{
    place();
}

bool CanvasFrame::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_pill && (event->type() == QEvent::Resize || event->type() == QEvent::Show))
        place();
    return QWidget::eventFilter(watched, event);
}

} // namespace wp
