#include "canvas/CanvasBar.h"

#include "app/Theme.h"
#include "canvas/CanvasView.h"
#include "core/Document.h"

#include <QComboBox>
#include <QEvent>
#include <QFontMetrics>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QTextDocument>
#include <QToolButton>

#include <cmath>

namespace wp {

CanvasBar::CanvasBar(Document *doc, CanvasView *canvas, QWidget *parent)
    : QWidget(parent)
    , m_doc(doc)
    , m_canvas(canvas)
{
    setObjectName(QStringLiteral("canvasBar"));
    setAutoFillBackground(true);
    auto *h = new QHBoxLayout(this);
    h->setContentsMargins(10, 4, 10, 4);
    h->setSpacing(4);
    setFixedHeight(34);

    m_layerLabel = new QLabel(this);
    m_layerLabel->setProperty("dim", true);
    // A long layer name must not widen the bar: the label takes only the room left over.
    m_layerLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    m_layerLabel->setTextFormat(Qt::PlainText);
    m_layerLabel->installEventFilter(this);
    h->addWidget(m_layerLabel, 100);

    // Art layer switcher, front to back: O L C U
    const ArtLayer order[]
        = { ArtLayer::Overlay, ArtLayer::Line, ArtLayer::Colour, ArtLayer::Underlay };
    for (ArtLayer a : order) {
        auto *b = new QToolButton(this);
        b->setText(artLayerShortName(a));
        b->setToolTip(tr("Draw on %1").arg(artLayerName(a)));
        b->setCheckable(true);
        b->setFixedSize(26, 26);
        connect(b, &QToolButton::clicked, this, [this, a]() { m_doc->setCurrentArtLayer(a); });
        m_art[int(a)] = b;
        h->addWidget(b);
    }
    h->addSpacing(10);

    m_onion = makeToggle(QStringLiteral("actions/onion-skin"), tr("Onion Skin (Alt+O)"));
    connect(m_onion, &QToolButton::toggled, this, [this](bool on) {
        OnionSkinSettings s = m_doc->onionSkin();
        if (s.enabled != on) {
            s.enabled = on;
            m_doc->setOnionSkin(s);
        }
    });
    m_lightTable = makeToggle(QStringLiteral("actions/light-table"), tr("Light Table (Shift+L)"));
    connect(m_lightTable, &QToolButton::toggled, this, [this](bool on) {
        ViewOptions v = m_doc->viewOptions();
        if (v.lightTable != on) {
            v.lightTable = on;
            m_doc->setViewOptions(v);
        }
    });
    m_grid = makeToggle(QStringLiteral("actions/grid"), tr("Grid (Ctrl+')"));
    connect(m_grid, &QToolButton::toggled, this, [this](bool on) {
        ViewOptions v = m_doc->viewOptions();
        if (v.showGrid != on) {
            v.showGrid = on;
            m_doc->setViewOptions(v);
        }
    });
    h->addWidget(m_onion);
    h->addWidget(m_lightTable);
    h->addWidget(m_grid);
    // Paint check views (G123): one button with the modes in a menu.
    m_check = makeToggle(QStringLiteral("actions/check-view"), tr("Check Views"));
    m_check->setPopupMode(QToolButton::InstantPopup);
    m_check->setCheckable(false);
    auto *checkMenu = new QMenu(m_check);
    struct Mode {
        CheckView view;
        const char *label;
    };
    const Mode modes[] = { { CheckView::Gap, QT_TR_NOOP("Gap Check") },
        { CheckView::Fill, QT_TR_NOOP("Fill Check") }, { CheckView::Ink, QT_TR_NOOP("Ink Check") },
        { CheckView::Paint, QT_TR_NOOP("Paint Check") },
        { CheckView::Transparency, QT_TR_NOOP("Transparency Check") },
        { CheckView::BlackBackground, QT_TR_NOOP("Black Background") } };
    for (const Mode &m : modes) {
        QAction *a = checkMenu->addAction(tr(m.label));
        a->setCheckable(true);
        a->setData(int(m.view));
        connect(a, &QAction::triggered, this, [this, view = m.view](bool on) {
            ViewOptions v = m_doc->viewOptions();
            v.checkView = on ? view : CheckView::None;
            m_doc->setViewOptions(v);
        });
        m_checkActions.push_back(a);
    }
    m_check->setMenu(checkMenu);
    h->addWidget(m_check);
    h->addStretch(1);

    m_rotation = new QLabel(this);
    m_rotation->setProperty("dim", true);
    m_rotation->setToolTip(tr("View rotation. Click to reset (Shift+X)."));
    m_rotation->setCursor(Qt::PointingHandCursor);
    m_rotation->installEventFilter(this);
    h->addWidget(m_rotation);

    m_mirror = makeToggle(QStringLiteral("actions/mirror"), tr("Mirror View"));
    connect(m_mirror, &QToolButton::toggled, m_canvas, &CanvasView::setMirrored);
    h->addWidget(m_mirror);

    auto *reset = new QToolButton(this);
    reset->setIcon(icon(QStringLiteral("actions/fit")));
    reset->setToolTip(tr("Reset View (Shift+M)"));
    reset->setFixedSize(26, 26);
    reset->setIconSize(QSize(20, 20));
    reset->setAutoRaise(true);
    connect(reset, &QToolButton::clicked, m_canvas, &CanvasView::resetView);
    connect(ThemeNotifier::instance(), &ThemeNotifier::themeChanged, reset,
        [reset]() { reset->setIcon(icon(QStringLiteral("actions/fit"))); });
    h->addWidget(reset);

    m_zoom = new QComboBox(this);
    m_zoom->setEditable(true);
    m_zoom->setInsertPolicy(QComboBox::NoInsert); // Typed values must not become list items
    m_zoom->setFixedWidth(80);
    m_zoom->setFixedHeight(26);
    for (int z : { 10, 25, 50, 75, 100, 150, 200, 400, 800 })
        m_zoom->addItem(QStringLiteral("%1%").arg(z), z / 100.0);
    connect(m_zoom, &QComboBox::activated, this,
        [this](int i) {
            const QVariant v = m_zoom->itemData(i);
            if (v.isValid())
                m_canvas->setZoom(v.toDouble());
        });
    connect(m_zoom->lineEdit(), &QLineEdit::editingFinished, this, [this]() {
        QString t = m_zoom->currentText();
        t.remove(QLatin1Char('%'));
        bool ok = false;
        const double v = t.trimmed().toDouble(&ok);
        if (ok && v > 0)
            m_canvas->setZoom(v / 100.0);
        refresh();
    });
    h->addWidget(m_zoom);

    connect(m_canvas, &CanvasView::viewChanged, this, &CanvasBar::refresh);
    connect(m_doc, &Document::currentArtLayerChanged, this, &CanvasBar::refresh);
    connect(m_doc, &Document::currentSubLayerChanged, this, &CanvasBar::refresh);
    connect(m_doc, &Document::currentLayerChanged, this, &CanvasBar::refresh);
    connect(m_doc, &Document::layersChanged, this, &CanvasBar::refresh);
    connect(m_doc, &Document::layerChanged, this, &CanvasBar::refresh);
    connect(m_doc, &Document::viewOptionsChanged, this, &CanvasBar::refresh);
    connect(m_doc, &Document::onionSkinChanged, this, &CanvasBar::refresh);
    connect(m_doc, &Document::currentFrameChanged, this, &CanvasBar::refresh);
    connect(m_doc, &Document::exposureChanged, this, &CanvasBar::refresh);
    connect(m_doc, &Document::drawingChanged, this, &CanvasBar::refresh);
    connect(m_doc, &Document::documentReset, this, &CanvasBar::refresh);
    refresh();
}

QToolButton *CanvasBar::makeToggle(const QString &iconName, const QString &tip)
{
    auto *b = new QToolButton(this);
    b->setIcon(icon(iconName));
    connect(ThemeNotifier::instance(), &ThemeNotifier::themeChanged, b,
        [b, iconName]() { b->setIcon(icon(iconName)); });
    b->setToolTip(tip);
    b->setCheckable(true);
    b->setAutoRaise(true);
    b->setFixedSize(26, 26);
    b->setIconSize(QSize(20, 20));
    return b;
}

bool CanvasBar::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_rotation && event->type() == QEvent::MouseButtonRelease) {
        m_canvas->resetRotation();
        return true;
    }
    if (watched == m_layerLabel
        && (event->type() == QEvent::Resize || event->type() == QEvent::FontChange))
        elideLayerText();
    return QWidget::eventFilter(watched, event);
}

void CanvasBar::elideLayerText()
{
    const QFontMetrics fm = m_layerLabel->fontMetrics();
    m_layerLabel->setMaximumWidth(fm.horizontalAdvance(m_layerText) + 2);
    m_layerLabel->setText(
        fm.elidedText(m_layerText, Qt::ElideMiddle, m_layerLabel->contentsRect().width()));
}

void CanvasBar::refresh()
{
    for (int i = 0; i < 4; ++i)
        if (m_art[i]) {
            QSignalBlocker b(m_art[i]);
            // A sub-layer is its own drawing target: no art layer button is "on".
            m_art[i]->setChecked(
                !m_doc->currentSubLayer() && ArtLayer(i) == m_doc->currentArtLayer());
        }
    {
        QSignalBlocker b1(m_onion), b2(m_lightTable), b3(m_grid), b4(m_mirror);
        m_onion->setChecked(m_doc->onionSkin().enabled);
        m_lightTable->setChecked(m_doc->viewOptions().lightTable);
        m_grid->setChecked(m_doc->viewOptions().showGrid);
        m_mirror->setChecked(m_canvas->isMirrored());
        for (QAction *a : m_checkActions)
            a->setChecked(a->data().toInt() == int(m_doc->viewOptions().checkView));
    }
    if (!m_zoom->lineEdit()->hasFocus())
        m_zoom->setEditText(QStringLiteral("%1%").arg(std::lround(m_canvas->zoom() * 100)));
    m_rotation->setText(QStringLiteral("%1°").arg(std::lround(m_canvas->rotation())));

    // HUD: frame, seconds + frames, then the layer / drawing / art mode.
    const Scene &scene = m_doc->scene();
    QString layerText = tr("Frame %1  ·  %2").arg(m_doc->currentFrame() + 1)
                            .arg(secondsPlusFrames(m_doc->currentFrame(), scene.fps));
    if (Layer *l = m_doc->currentLayer()) {
        layerText += QStringLiteral("  ·  ") + l->name;
        if (l->isDrawingLayer()) {
            const QString cell = l->drawingNameAt(m_doc->currentFrame());
            layerText += cell.isEmpty() ? tr("  ·  empty cell") : tr("  ·  drawing %1").arg(cell);
            const SubLayerDef *sub = l->subLayer(m_doc->currentSubLayer());
            if (sub)
                layerText += tr("  ·  sub-layer %1").arg(sub->name);
            const ArtMode mode
                = sub ? sub->mode : l->artMode[size_t(int(m_doc->currentArtLayer()))];
            layerText += mode == ArtMode::Bitmap ? tr("  ·  bitmap") : tr("  ·  vector");
        }
    }
    m_layerText = layerText;
    m_layerLabel->setToolTip(Qt::convertFromPlainText(layerText));
    elideLayerText();
}

} // namespace wp
