// The timeline's options card, and how tall the panel is.

#include "panels/timeline/TimelinePanel.h"

#include "app/PlaybackController.h"
#include "app/Preferences.h"
#include "core/CelTiming.h"
#include "core/OnionSkins.h"
#include "widgets/OptionsForm.h"

#include <QSplitter>

#include <algorithm>

namespace wp {

namespace {

    bool flag(const char *key, bool fallback)
    {
        return Preferences::instance()->value(QLatin1String(key), fallback).toBool();
    }

    void store(const char *key, const QVariant &value)
    {
        Preferences::instance()->setValue(QLatin1String(key), value);
    }

} // namespace

void TimelineView::loadOptions()
{
    m_pictures = flag("timeline/pictures", true);
    m_seconds = flag("timeline/seconds", false);
    m_follow = flag("timeline/follow", true);
    m_scrubDrawings = flag("timeline/scrubDrawings", false);
    pushDrawingOptions();
}

// How new drawings are made is the document's business.
void TimelineView::pushDrawingOptions()
{
    if (!m_doc)
        return;
    ViewOptions v = m_doc->viewOptions();
    v.newDrawingLength
        = std::clamp(Preferences::instance()->value("timeline/newLength", 1).toInt(), 1, 24);
    v.newDrawingOnHold = flag("timeline/newOnHold", false);
    m_doc->setViewOptions(v);
}

void TimelineView::setPictures(bool on)
{
    m_pictures = on;
    store("timeline/pictures", on);
    update();
}

void TimelineView::setSecondsRuler(bool on)
{
    m_seconds = on;
    store("timeline/seconds", on);
    update();
}

void TimelineView::setFollowPlayhead(bool on)
{
    m_follow = on;
    store("timeline/follow", on);
    if (on && m_doc)
        ensureFrameVisible(m_doc->currentFrame());
}

void TimelineView::setScrubByDrawing(bool on)
{
    m_scrubDrawings = on;
    store("timeline/scrubDrawings", on);
}

// The frame the pointer on the ruler goes to.
int TimelineView::scrubFrame(int x) const
{
    const int frame = clampFrame(frameAtX(x));
    const Layer *l = m_doc->currentLayer();
    if (!m_scrubDrawings || !l || !l->isDrawingLayer() || l->drawingNameAt(frame).isEmpty())
        return frame;
    return l->exposureStart(frame);
}

int TimelinePanel::fittingHeight() const
{
    const int bar = m_bar->sizeHint().height();
    if (m_collapsed)
        return bar;
    const int sound = m_doc && m_doc->scene().kind == ProjectKind::Animation ? int(m_doc->scene().sound.size()) : 0;
    const int rows = std::clamp(m_view->rowCount() + sound, 1, m_maxRows);
    const auto *cameras = findChild<QWidget *>(QStringLiteral("cameraSwitches"));
    const int switches = cameras && !cameras->isHidden() ? cameras->sizeHint().height() : 0;
    return m_view->rulerHeight() + rows * m_view->rowHeight() + 12 + bar + switches;
}

// The divider that decides the height: the first one above the panel that runs
// across.
QSplitter *TimelinePanel::splitAbove(QWidget **child)
{
    *child = this;
    while (QWidget *parent = (*child)->parentWidget()) {
        auto *split = qobject_cast<QSplitter *>(parent);
        if (split && split->orientation() == Qt::Vertical && split->count() > 1)
            return split;
        *child = parent;
    }
    return nullptr;
}

void TimelinePanel::giveRoomBack()
{
    QWidget *child = nullptr;
    QSplitter *split = splitAbove(&child);
    if (!split || !m_collapsed || isVisible() || m_openHeight <= 0)
        return;
    const int around = m_around;
    for (QWidget *w = parentWidget(); w && w != split; w = w->parentWidget())
        w->setMinimumHeight(0);
    QList<int> sizes = split->sizes();
    const int at = split->indexOf(child);
    const int other = at > 0 ? at - 1 : 1;
    const int target = m_openHeight + around;
    sizes[other] = std::max(0, sizes[other] + sizes[at] - target);
    sizes[at] = target;
    split->setSizes(sizes);
}

void TimelinePanel::hideEvent(QHideEvent *event)
{
    QWidget::hideEvent(event);
    // Only when something else shows in its place, not when all panels go.
    if (m_collapsed && parentWidget() && parentWidget()->isVisible())
        QMetaObject::invokeMethod(this, &TimelinePanel::giveRoomBack, Qt::QueuedConnection);
}

void TimelinePanel::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    if (m_collapsed)
        QMetaObject::invokeMethod(this, &TimelinePanel::applyHeight, Qt::QueuedConnection);
}

// Gives the panel `height` by moving the divider above it. A panel that is
// floating or shown on its own is resized by itself.
void TimelinePanel::applyHeight()
{
    QWidget *child = nullptr;
    QSplitter *split = splitAbove(&child);
    // The panel's header and margins stay as they are. A folded panel does not
    // fill its place, so they are measured while it is open.
    if (maximumHeight() == QWIDGETSIZE_MAX)
        m_around = split ? std::max(0, child->height() - height()) : 0;
    const int around = split ? m_around : 0;
    m_view->setVisible(!m_collapsed);
    setMaximumHeight(m_collapsed ? m_bar->sizeHint().height() : QWIDGETSIZE_MAX);
    // What holds the panel asks for more room than a row of buttons needs.
    for (QWidget *w = parentWidget(); split && w && w != split; w = w->parentWidget())
        w->setMinimumHeight(m_collapsed ? m_bar->sizeHint().height() + (w == child ? around : 0) : 0);
    if (!m_collapsed && !m_autoHeight && !m_restoreHeight)
        return;
    const int wanted = m_restoreHeight ? m_openHeight : fittingHeight();
    if (split) {
        QList<int> sizes = split->sizes();
        const int at = split->indexOf(child);
        const int other = at > 0 ? at - 1 : 1;
        const int target = wanted + around;
        sizes[other] = std::max(0, sizes[other] + sizes[at] - target);
        sizes[at] = target;
        split->setSizes(sizes);
    } else if (window() == this) {
        resize(width(), wanted);
    }
}

void TimelinePanel::setCollapsed(bool on)
{
    if (on == m_collapsed)
        return;
    // The height it had comes back with it.
    if (on && isVisible()) {
        m_openHeight = height();
        store("timeline/openHeight", m_openHeight);
    }
    m_collapsed = on;
    store("timeline/collapsed", on);
    m_collapse->setIconName(on ? QStringLiteral("actions/expand-up") : QStringLiteral("actions/expand"));
    m_collapse->setToolTip(on ? tr("Show the frames") : tr("Fold down to the buttons"));
    m_restoreHeight = !on && !m_autoHeight && m_openHeight > 0;
    applyHeight();
    m_restoreHeight = false;
}

void TimelinePanel::setAutoHeight(bool on, int maxRows)
{
    m_autoHeight = on;
    m_maxRows = std::clamp(maxRows, 1, 30);
    store("timeline/autoHeight", on);
    store("timeline/maxRows", m_maxRows);
    applyHeight();
}

void TimelinePanel::openOptions()
{
    if (!m_doc)
        return;
    if (m_card && m_card->isVisible()) {
        m_card->dismiss();
        return;
    }
    if (m_card)
        m_card->deleteLater();
    m_card = new kit::Card(window());
    auto *form = new OptionsForm;
    form->setMinimumWidth(kit::px(290));
    Document *doc = m_doc;
    auto viewOption = [doc](bool ViewOptions::*field, bool on) {
        ViewOptions v = doc->viewOptions();
        v.*field = on;
        doc->setViewOptions(v);
    };

    form->addSection(tr("Look"));
    form->addCheck(tr("Pictures in cels"), m_view->pictures(),
        [this](bool on) { m_view->setPictures(on); });
    form->addSlider(tr("Row height"), 22, 96, m_view->rowHeight(), 0,
        [this](double v) {
            m_view->setRowHeight(int(v));
            applyHeight();
        });
    form->addButtonRow(tr("Ruler"), { tr("Frames"), tr("Seconds") }, m_view->secondsRuler() ? 1 : 0,
        [this](int i) { m_view->setSecondsRuler(i == 1); });
    form->addCheck(tr("Height follows the layers"), m_autoHeight,
        [this](bool on) { setAutoHeight(on, m_maxRows); });
    form->addSlider(tr("Rows at most"), 1, 30, m_maxRows, 0,
        [this](double v) { setAutoHeight(m_autoHeight, int(v)); });

    form->addSection(tr("Playing"));
    if (m_playback) {
        form->addCheck(tr("Loop"), m_playback->loop(),
            [this](bool on) { m_playback->setLoop(on); });
        form->addCheck(tr("Return to the start afterwards"), m_playback->returnToStart(),
            [this](bool on) { m_playback->setReturnToStart(on); });
        form->addCheck(tr("End with the last drawing"), m_playback->rangeFollowsContent(),
            [this](bool on) { m_playback->setRangeFollowsContent(on); });
    }
    form->addCheck(tr("Follow the playhead"), m_view->followsPlayhead(),
        [this](bool on) { m_view->setFollowPlayhead(on); });
    form->addButtonRow(tr("Drag the ruler by"), { tr("Frames"), tr("Drawings") },
        m_view->scrubsByDrawing() ? 1 : 0, [this](int i) { m_view->setScrubByDrawing(i == 1); });

    form->addSection(tr("Drawings"));
    form->addSlider(
        tr("Frames per new drawing"), 1, 24, doc->viewOptions().newDrawingLength, 0,
        [this](double v) {
            store("timeline/newLength", int(v));
            m_view->pushDrawingOptions();
        });
    form->addCheck(tr("Drawing on a held frame starts a new one"), doc->viewOptions().newDrawingOnHold,
        [this](bool on) {
            store("timeline/newOnHold", on);
            m_view->pushDrawingOptions();
        });
    form->addCheck(tr("Drawing on an empty frame makes one"), doc->viewOptions().autoCreateDrawing,
        [viewOption](bool on) { viewOption(&ViewOptions::autoCreateDrawing, on); });
    form->addCheck(tr("Extend the drawing before instead"), timing::extendOnDraw(),
        [](bool on) { timing::setExtendOnDraw(on); });
    form->addCheck(tr("New drawings replace the next frame"), doc->viewOptions().overwriteCells,
        [viewOption](bool on) {
            viewOption(&ViewOptions::overwriteCells, on);
            Preferences::instance()->setOverwriteCells(on);
        });
    form->addCheck(tr("Onion skin"), doc->onionSkin().enabled, [doc](bool on) {
        OnionSkinSettings o = doc->onionSkin();
        o.enabled = on;
        doc->setOnionSkin(o);
    });
    form->addCheck(tr("Hide shy layers"), doc->viewOptions().hideShyLayers,
        [viewOption](bool on) { viewOption(&ViewOptions::hideShyLayers, on); });
    m_card->setContent(form);
    m_card->openAt(m_options, Qt::TopEdge);
}

} // namespace wp
