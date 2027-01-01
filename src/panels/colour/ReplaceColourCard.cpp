#include "panels/colour/ReplaceColourCard.h"

#include "panels/colour/ColourOps.h"
#include "widgets/kit/Kit.h"

#include <QElapsedTimer>
#include <QLabel>
#include <QMainWindow>
#include <QPainter>
#include <QPointer>
#include <QPushButton>
#include <QSignalBlocker>
#include <QStatusBar>
#include <QVBoxLayout>

namespace wp {

namespace {

    QIcon chip(const QColor &c)
    {
        QPixmap pm(32, 32);
        pm.fill(Qt::transparent);
        QPainter p(&pm);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(QPen(QColor(128, 128, 128), 2));
        p.setBrush(c);
        p.drawRoundedRect(QRectF(2, 2, 28, 28), 7, 7);
        return QIcon(pm);
    }

} // namespace

ReplaceColourCard::ReplaceColourCard(Document *doc, ColorId from, QWidget *parent)
    : QWidget(parent)
    , m_doc(doc)
{
    setFixedWidth(kit::px(232));
    auto *v = new QVBoxLayout(this);
    v->setContentsMargins(kit::px(2), kit::px(2), kit::px(2), kit::px(2));
    v->setSpacing(kit::px(5));

    m_from = new kit::Choice(tr("Replace"), this);
    m_from->setObjectName(QStringLiteral("replaceFrom"));
    m_to = new kit::Choice(tr("With"), this);
    m_to->setObjectName(QStringLiteral("replaceTo"));
    v->addWidget(m_from);
    v->addWidget(m_to);

    m_scope = new kit::PillRow({ tr("Drawing"), tr("Layer"), tr("Scene") }, 1, this);
    m_scope->setToolTip(tr("The drawing shown, every drawing of the chosen layer, or all layers."));
    v->addWidget(m_scope);
    m_tolerance = new kit::SliderBar(tr("Tolerance"), 0, 50, 8, 0, this);
    m_tolerance->setSuffix(QStringLiteral("%"));
    m_tolerance->setToolTip(tr("For painted art: how far a pixel may be from the colour."));
    v->addWidget(m_tolerance);
    m_count = new QLabel(this);
    m_count->setProperty("dim", true);
    m_count->setWordWrap(true);
    m_count->setMinimumHeight(kit::px(34));
    v->addWidget(m_count);
    m_apply = new QPushButton(tr("Replace"), this);
    m_apply->setObjectName(QStringLiteral("replaceApply"));
    v->addWidget(m_apply);

    fill(from, 0);

    m_timer.setInterval(0);
    connect(&m_timer, &QTimer::timeout, this, [this]() { countSome(); });
    connect(m_from, &QComboBox::currentIndexChanged, this, [this]() { restart(); });
    connect(m_to, &QComboBox::currentIndexChanged, this, [this]() { restart(); });
    connect(m_scope, &kit::PillRow::picked, this, [this]() { restart(); });
    connect(m_tolerance, &kit::SliderBar::valueChanged, this, [this]() { restart(); });
    connect(m_apply, &QPushButton::clicked, this, [this]() { apply(); });
    connect(m_doc, &Document::drawingChanged, this, [this]() { restart(); });
    connect(m_doc, &Document::currentFrameChanged, this, [this]() { restart(); });
    // Another layer, or a lock, changes what would be replaced.
    connect(m_doc, &Document::currentLayerChanged, this, [this]() { restart(); });
    connect(m_doc, &Document::layerChanged, this, [this]() { restart(); });
    connect(m_doc, &Document::layersChanged, this, [this]() { restart(); });
    // An undo can take a listed colour away: replacing with it would break the art.
    connect(m_doc, &Document::paletteChanged, this, [this]() {
        fill(this->from(), this->to());
        restart();
    });
    restart();
}

// The colours to choose from: those in palettes, and the free colours in hand
// or in the art. `from` and `to` stay chosen while they exist.
void ReplaceColourCard::fill(ColorId from, ColorId to)
{
    const QSignalBlocker blockFrom(m_from), blockTo(m_to);
    m_from->clear();
    m_to->clear();
    QVector<std::pair<QString, ColorId>> items;
    QSet<ColorId> listed;
    auto add = [&](const QString &text, ColorId id) {
        if (id && !listed.contains(id)) {
            listed.insert(id);
            items.push_back({ text, id });
        }
    };
    const PaletteList &pl = m_doc->scene().palettes;
    for (ColorId id : { from, to, m_doc->currentColor(), m_doc->secondaryColor() })
        if (isFreeColor(id))
            add(pl.colorOf(id).name().toUpper(), id);
    for (const Palette &p : pl.palettes)
        for (const Swatch &s : p.swatches)
            add(pl.palettes.size() > 1 ? QStringLiteral("%1 / %2").arg(p.name, s.name) : s.name, s.id);
    const QHash<ColorId, colourops::Usage> used = colourops::colourUsage(m_doc->scene());
    for (auto it = used.constBegin(); it != used.constEnd() && items.size() < 2000; ++it)
        if (isFreeColor(it.key()))
            add(pl.colorOf(it.key()).name().toUpper(), it.key());
    for (const auto &item : items) {
        const QIcon icon = chip(pl.colorOf(item.second));
        m_from->addItem(icon, item.first, qulonglong(item.second));
        m_to->addItem(icon, item.first, qulonglong(item.second));
    }

    if (!listed.contains(from) && !items.isEmpty())
        from = items.first().second;
    setFrom(from);
    if (!listed.contains(to)) {
        to = m_doc->currentColor();
        if (to == from || !to)
            to = m_doc->secondaryColor();
        if (to == from || !listed.contains(to))
            for (const auto &item : items)
                if (item.second != from) {
                    to = item.second;
                    break;
                }
    }
    setTo(to);
}

ColorId ReplaceColourCard::from() const
{
    return m_from->currentData().toULongLong();
}

ColorId ReplaceColourCard::to() const
{
    return m_to->currentData().toULongLong();
}

colourops::Scope ReplaceColourCard::scope() const
{
    return colourops::Scope(m_scope->current());
}

void ReplaceColourCard::setFrom(ColorId id)
{
    m_from->setCurrentIndex(m_from->findData(qulonglong(id)));
}

void ReplaceColourCard::setTo(ColorId id)
{
    m_to->setCurrentIndex(m_to->findData(qulonglong(id)));
}

void ReplaceColourCard::setScope(colourops::Scope scope)
{
    m_scope->setCurrent(int(scope));
    restart();
}

void ReplaceColourCard::setTolerance(int tolerance)
{
    m_tolerance->setValue(tolerance);
    restart();
}

void ReplaceColourCard::restart()
{
    m_hits = {};
    m_next = 0;
    m_todo = colourops::drawingsIn(*m_doc, scope(), &m_locked);
    m_count->setText(tr("Counting..."));
    m_apply->setEnabled(false);
    m_timer.start();
}

void ReplaceColourCard::countSome()
{
    // A few drawings per turn, so the card and the canvas stay responsive.
    const colourops::Replacement r
        = colourops::replacement(*m_doc, from(), to(), int(m_tolerance->value()));
    QElapsedTimer clock;
    clock.start();
    while (m_next < m_todo.size() && clock.elapsed() < 8) {
        const auto &[layer, name] = m_todo[m_next++];
        const Layer *l = m_doc->scene().findLayer(layer);
        if (const Drawing *d = l ? l->findDrawing(name) : nullptr) {
            Drawing copy = *d; // Shares the pixels: a dry run changes nothing
            colourops::replaceInDrawing(copy, r, true, &m_hits);
        }
    }
    if (m_next >= m_todo.size()) {
        m_timer.stop();
        showCount();
    }
}

void ReplaceColourCard::showCount()
{
    QString text;
    if (from() == to()) {
        text = tr("Choose two different colours.");
    } else if (m_hits.none()) {
        text = tr("Nothing here uses that colour.");
    } else {
        QStringList parts;
        if (m_hits.objects)
            parts << (m_hits.objects == 1 ? tr("1 line or fill")
                                          : tr("%1 lines and fills").arg(m_hits.objects));
        if (m_hits.pixels)
            parts << (m_hits.pixels == 1 ? tr("1 pixel") : tr("%1 pixels").arg(m_hits.pixels));
        const QString what = parts.join(tr(" and "));
        text = m_hits.drawings == 1 ? tr("%1 in 1 drawing.").arg(what)
                                    : tr("%1 in %2 drawings.").arg(what).arg(m_hits.drawings);
    }
    if (m_locked)
        text += QLatin1Char(' ') + tr("Locked layers are left alone.");
    m_count->setText(text);
    m_apply->setEnabled(from() != to() && !m_hits.none());
}

const colourops::Hits &ReplaceColourCard::countNow()
{
    while (m_timer.isActive())
        countSome();
    return m_hits;
}

QString ReplaceColourCard::countText() const
{
    return m_count->text();
}

colourops::Hits ReplaceColourCard::apply()
{
    const colourops::Hits hits = colourops::replaceColour(
        m_doc, colourops::replacement(*m_doc, from(), to(), int(m_tolerance->value())), scope());
    if (!hits.none())
        emit done(hits.drawings == 1 ? tr("Replaced the colour in 1 drawing.")
                                     : tr("Replaced the colour in %1 drawings.").arg(hits.drawings));
    restart();
    return hits;
}

kit::Card *openReplaceColourCard(Document *doc, QWidget *window, const QRect &anchor, ColorId from)
{
    static QPointer<kit::Card> open;
    delete open;
    auto *card = new kit::Card(window);
    open = card;
    auto *content = new ReplaceColourCard(doc, from);
    card->setContent(content);
    QObject::connect(content, &ReplaceColourCard::done, card, [window](const QString &message) {
        if (auto *main = qobject_cast<QMainWindow *>(window); main && main->statusBar())
            main->statusBar()->showMessage(message, 4000);
    });
    QObject::connect(card, &kit::Card::closed, card, &QObject::deleteLater);
    // Another project has other colours.
    QObject::connect(doc, &Document::documentReset, card, &kit::Card::dismiss);
    card->openAt(anchor, Qt::LeftEdge);
    return card;
}

} // namespace wp
