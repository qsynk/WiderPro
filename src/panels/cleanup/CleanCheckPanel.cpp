#include "panels/cleanup/CleanCheckPanel.h"

#include "app/CommandRegistry.h"
#include "app/MainWindow.h"
#include "app/Theme.h"
#include "canvas/CanvasView.h"
#include "core/Document.h"
#include "core/Scene.h"
#include "render/Renderer.h"
#include "widgets/OptionsForm.h"
#include "widgets/kit/Panel.h"

#include <QEvent>
#include <QLabel>
#include <QListWidget>
#include <QPainter>
#include <QtConcurrent/QtConcurrentRun>
#include <QVBoxLayout>

#include <algorithm>

namespace wp {

CleanCheckPanel::CleanCheckPanel(const AppContext &ctx, QWidget *parent)
    : QWidget(parent)
    , m_ctx(ctx)
{
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    auto *bar = new kit::PanelBar(this);
    bar->add(QStringLiteral("actions/search"), tr("Check\nLooks through the drawings."), [this] { start(); });
    m_prev = bar->add(QStringLiteral("actions/prev"), tr("Previous place"), [this] { step(-1); });
    m_next = bar->add(QStringLiteral("actions/next"), tr("Next place"), [this] { step(1); });
    m_fix = bar->add(QStringLiteral("actions/check"), tr("Repair this one"), [this] { repairCurrent(); });
    m_fixAll = bar->addRight(QStringLiteral("actions/check-view"),
        tr("Repair all that is safe\nGaps in vector lines, specks and pinholes, as one step."),
        [this] { repairAll(); });
    root->addWidget(bar);

    m_scope = new kit::PillRow({ tr("All layers"), tr("This layer") }, 0, this);
    connect(m_scope, &kit::PillRow::picked, this, [this](int i) { m_allLayers = i == 0; });
    root->addWidget(m_scope);

    m_look = new QWidget(this);
    m_look->setMinimumHeight(kit::px(110));
    m_look->installEventFilter(this);
    root->addWidget(m_look, 2);

    m_list = new QListWidget(this);
    m_list->setItemDelegate(new kit::RowDelegate(m_list));
    kit::makeFlat(m_list);
    root->addWidget(m_list, 3);

    m_status = new QLabel(this);
    m_status->setWordWrap(true);
    m_status->setContentsMargins(kit::px(8), kit::px(2), kit::px(8), kit::px(2));
    root->addWidget(m_status);

    auto *form = new OptionsForm(this);
    form->addSection(tr("What to look for"), true);
    form->addCheck(tr("Gaps in lines"), m_settings.gaps, [this](bool on) { m_settings.gaps = on; });
    form->addSlider(tr("Gap up to"), 2, 60, m_settings.gap, 0, [this](double v) { m_settings.gap = v; }, tr(" px"));
    form->addCheck(tr("Specks"), m_settings.specks, [this](bool on) { m_settings.specks = on; });
    form->addSlider(tr("Speck up to"), 1, 40, m_settings.speck, 0, [this](double v) { m_settings.speck = v; }, tr(" px"));
    form->addCheck(tr("Unpainted areas"), m_settings.holes, [this](bool on) { m_settings.holes = on; });
    form->addSlider(tr("Fill holes up to"), 1, 60, m_settings.hole, 0, [this](double v) { m_settings.hole = v; }, tr(" px"));
    root->addWidget(form);

    connect(m_list, &QListWidget::currentRowChanged, this, [this](int row) {
        if (row >= 0)
            show(row);
    });
    connect(m_list, &QListWidget::itemClicked, this, [this](QListWidgetItem *i) { show(m_list->row(i)); });
    connect(&m_work, &QFutureWatcherBase::finished, this, [this] {
        take();
        startNext();
    });
    connect(m_ctx.doc, &Document::documentReset, this, &CleanCheckPanel::clear);
    connect(m_ctx.doc, &Document::drawingChanged, m_look, QOverload<>::of(&QWidget::update));
    updateState();
}

void CleanCheckPanel::setAllLayers(bool on)
{
    m_allLayers = on;
    m_scope->setCurrent(on ? 0 : 1);
}

void CleanCheckPanel::clear()
{
    m_checking = false;
    m_work.setFuture({});
    m_cels.clear();
    m_done = 0;
    m_findings.clear();
    m_list->clear();
    updateState();
}

void CleanCheckPanel::start()
{
    clear();
    m_cels = cleancheck::cels(m_ctx.doc->scene(), m_allLayers ? 0 : m_ctx.doc->currentLayerUid());
    m_checking = !m_cels.isEmpty();
    if (m_checking)
        startNext();
    updateState();
}

void CleanCheckPanel::finish()
{
    while (m_checking) {
        take();
        startNext();
    }
}

void CleanCheckPanel::startNext()
{
    if (!m_checking)
        return;
    const Scene &scene = m_ctx.doc->scene();
    const Layer *l = nullptr;
    const Drawing *d = nullptr;
    while (m_done < m_cels.size() && !d) {
        l = scene.findLayer(m_cels[m_done].layer);
        d = l ? l->findDrawing(m_cels[m_done].drawing) : nullptr;
        if (!d)
            ++m_done;
    }
    if (!d) {
        m_checking = false;
        updateState();
        return;
    }
    // The thread works on a copy: pictures and points are shared until
    // somebody edits them, paths are made its own.
    Drawing copy = *d;
    const auto own = [](ArtContent &art) {
        for (FillRegion &f : art.fills)
            if (f.path.elementCount())
                f.path.setElementPositionAt(0, f.path.elementAt(0).x, f.path.elementAt(0).y);
    };
    for (ArtContent &art : copy.art)
        own(art);
    const cleancheck::Cel cel = m_cels[m_done];
    m_work.setFuture(QtConcurrent::run(
        [copy, cel, palettes = scene.palettes, settings = m_settings] {
            auto found = cleancheck::checkDrawing(copy, palettes, settings);
            for (cleancheck::Finding &f : found) {
                f.layer = cel.layer;
                f.drawing = cel.drawing;
                f.frame = cel.frame;
            }
            return found;
        }));
}

void CleanCheckPanel::take()
{
    if (!m_checking || m_done >= m_cels.size())
        return;
    auto future = m_work.future();
    ++m_done;
    addRows(future.result());
    updateState();
}

void CleanCheckPanel::addRows(const QVector<cleancheck::Finding> &more)
{
    for (const cleancheck::Finding &f : more) {
        const Layer *l = m_ctx.doc->layer(f.layer);
        m_findings << f;
        QString text = tr("%1 · %2, drawing %3").arg(cleancheck::kindName(f.kind), l ? l->name : QString(), f.drawing);
        if (!f.safe)
            text += tr(" (by hand)");
        new QListWidgetItem(text, m_list);
    }
}

void CleanCheckPanel::updateState()
{
    const int row = m_list->currentRow();
    m_prev->setEnabled(!m_findings.isEmpty());
    m_next->setEnabled(!m_findings.isEmpty());
    m_fix->setEnabled(row >= 0 && row < m_findings.size() && m_findings[row].safe);
    m_fixAll->setEnabled(!isChecking()
        && std::any_of(m_findings.cbegin(), m_findings.cend(), [](const auto &f) { return f.safe; }));
    if (isChecking())
        m_status->setText(tr("Checking drawing %1 of %2").arg(m_done + 1).arg(m_cels.size()));
    else if (m_cels.isEmpty())
        m_status->setText(tr("Press the magnifier to check the drawings."));
    else if (m_findings.isEmpty())
        m_status->setText(tr("Nothing found in %n drawing(s).", "", int(m_cels.size())));
    else
        m_status->setText(tr("%n place(s) to look at", "", int(m_findings.size())));
    m_look->update();
}

void CleanCheckPanel::show(int index)
{
    if (index < 0 || index >= m_findings.size())
        return;
    const cleancheck::Finding &f = m_findings[index];
    Document *doc = m_ctx.doc;
    const Layer *l = doc->layer(f.layer);
    if (!l)
        return;
    doc->setCurrentLayer(f.layer);
    // The drawing may be exposed elsewhere by now.
    int frame = f.frame;
    if (frame >= l->exposure.size() || l->exposure[frame] != f.drawing)
        frame = std::max(0, int(l->exposure.indexOf(f.drawing)));
    doc->setCurrentFrame(frame);
    if (m_ctx.canvas) {
        const QRectF there = l->worldTransform(frame).mapRect(f.box);
        const double side = std::max({ there.width() * 3, there.height() * 3, 240.0 });
        m_ctx.canvas->fitStageRect(QRectF(there.center() - QPointF(side, side) / 2, QSizeF(side, side)));
    }
    {
        const QSignalBlocker block(m_list);
        m_list->setCurrentRow(index);
    }
    updateState();
}

void CleanCheckPanel::step(int by)
{
    const int n = int(m_findings.size());
    if (n)
        show(m_list->currentRow() < 0 ? (by > 0 ? 0 : n - 1) : (m_list->currentRow() + by + n) % n);
}

void CleanCheckPanel::repairThese(const QVector<cleancheck::Finding> &which)
{
    finish();
    const int row = m_list->currentRow();
    if (!cleancheck::repair(*m_ctx.doc, which))
        return;
    // Look again at the drawings that changed.
    QVector<cleancheck::Finding> kept = m_findings;
    m_findings.clear();
    m_list->clear();
    QVector<cleancheck::Finding> out;
    for (const cleancheck::Cel &cel : std::as_const(m_cels)) {
        const bool changed = std::any_of(which.cbegin(), which.cend(),
            [&](const auto &f) { return f.safe && f.layer == cel.layer && f.drawing == cel.drawing; });
        if (changed)
            out += cleancheck::checkCel(m_ctx.doc->scene(), cel, m_settings);
        else
            for (const auto &f : std::as_const(kept))
                if (f.layer == cel.layer && f.drawing == cel.drawing)
                    out << f;
    }
    addRows(out);
    updateState();
    if (row >= 0 && !m_findings.isEmpty())
        show(std::min(row, int(m_findings.size()) - 1));
}

void CleanCheckPanel::repairCurrent()
{
    const int row = m_list->currentRow();
    if (row >= 0 && row < m_findings.size())
        repairThese({ m_findings[row] });
}

void CleanCheckPanel::repairAll()
{
    finish();
    repairThese(QVector<cleancheck::Finding>(m_findings));
}

bool CleanCheckPanel::eventFilter(QObject *watched, QEvent *event)
{
    if (watched != m_look || event->type() != QEvent::Paint)
        return false;
    QPainter p(m_look);
    const QRect area = m_look->rect().adjusted(kit::px(6), kit::px(4), -kit::px(6), -kit::px(4));
    const int row = m_list->currentRow();
    const Layer *l = row >= 0 && row < m_findings.size() ? m_ctx.doc->layer(m_findings[row].layer) : nullptr;
    const Drawing *d = l ? l->findDrawing(m_findings[row].drawing) : nullptr;
    if (!d) {
        p.setPen(Theme::colors().textDim);
        p.drawText(area, Qt::AlignCenter | Qt::TextWordWrap, tr("A place that is chosen is shown here, close up."));
        return true;
    }
    const QRectF box = m_findings[row].box;
    const double side = std::max({ box.width() * 4, box.height() * 4, 60.0 });
    const double s = std::min(area.width(), area.height()) / side;
    p.fillRect(area, Qt::white);
    p.setClipRect(area);
    p.setRenderHint(QPainter::Antialiasing);
    p.save();
    p.translate(QRectF(area).center());
    p.scale(s, s);
    p.translate(-box.center());
    Renderer::drawCel(p, *l, *d, m_ctx.doc->scene().palettes, DrawingStyle {});
    p.restore();
    p.setPen(QPen(Renderer::checkGapColour(), 1.6));
    p.setBrush(Qt::NoBrush);
    const double r = std::max(std::hypot(box.width(), box.height()) / 2 * s, double(kit::px(7))) + kit::px(3);
    p.drawEllipse(QRectF(area).center(), r, r);
    return true;
}

WP_REGISTER_PANEL({ "cleancheck", QT_TRANSLATE_NOOP("wp::Panels", "Clean-up Check"),
    Qt::RightDockWidgetArea, false, 30, "right-top",
    [](const AppContext &ctx, QWidget *parent) -> QWidget * {
        return new CleanCheckPanel(ctx, parent);
    } })

WP_REGISTER_COMMAND({ "drawing.cleanCheck", QT_TRANSLATE_NOOP("wp::Commands", "Check Drawings for Gaps and Specks"),
    "Drawing", 707, {},
    [](const AppContext &ctx) {
        auto *window = qobject_cast<MainWindow *>(ctx.window);
        if (!window)
            return;
        window->showPanel(QStringLiteral("cleancheck"));
        if (auto *panel = window->findChild<CleanCheckPanel *>())
            panel->start();
    },
    {}, {}, "cspui/panel-cleancheck" })

} // namespace wp
