#include "panels/colour/ColourPanel.h"

#include "app/Preferences.h"
#include "app/Theme.h"
#include "core/Layer.h"
#include "panels/colour/ArtColours.h"
#include "panels/colour/ReplaceColourCard.h"
#include "panels/colour/SwatchCard.h"
#include "widgets/OptionsForm.h"
#include "widgets/colour/ColourWidgets.h"
#include "widgets/colour/PaletteView.h"
#include "widgets/kit/Kit.h"
#include "widgets/kit/Panel.h"

#include <QApplication>
#include <QClipboard>
#include <QCursor>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QMainWindow>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QStatusBar>
#include <QVBoxLayout>

#include <algorithm>

namespace wp {

namespace {

    // The colour that is drawn with, beside "Keep in palette".
    class Chip : public QWidget {
    public:
        using QWidget::QWidget;
        QColor colour;
        QSize sizeHint() const override { return QSize(kit::px(20), kit::px(20)); }

    protected:
        void paintEvent(QPaintEvent *) override
        {
            QPainter p(this);
            p.setRenderHint(QPainter::Antialiasing);
            if (colour.alpha() < 255)
                paintChecker(&p, rect().adjusted(2, 2, -2, -2), 4);
            p.setPen(QPen(Theme::colors().border, 1));
            p.setBrush(colour);
            p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), kit::px(5), kit::px(5));
        }
    };

} // namespace

ColourPanel::ColourPanel(const AppContext &ctx, QWidget *parent)
    : QWidget(parent)
    , m_ctx(ctx)
{
    auto *v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);

    m_bar = new kit::PanelBar(this);
    m_bar->add(QStringLiteral("actions/palette-new"), tr("New palette"), [this]() { newPalette(); })
        ->setObjectName(QStringLiteral("newPalette"));
    m_bar->add(QStringLiteral("actions/swatch-add"), tr("Add the current colour to the chosen palette"),
             [this]() { addColour(m_palette); })
        ->setObjectName(QStringLiteral("newColour"));
    m_bar->addGap();
    kit::IconButton *sort = m_bar->add(QStringLiteral("actions/sort"), tr("Sort the chosen palette"));
    sort->setObjectName(QStringLiteral("sortColours"));
    connect(sort, &QToolButton::clicked, this, [this, sort]() {
        QMenu menu(this);
        menu.addAction(tr("By Hue"), this, [this]() { sortBy(colourops::SortBy::Hue); });
        menu.addAction(tr("By Lightness"), this, [this]() { sortBy(colourops::SortBy::Lightness); });
        menu.addAction(tr("By Name"), this, [this]() { sortBy(colourops::SortBy::Name); });
        menu.addAction(tr("Most Used First"), this, [this]() { sortBy(colourops::SortBy::Use); });
        menu.exec(sort->mapToGlobal(QPoint(0, sort->height())));
    });
    m_viewButton = m_bar->add(QStringLiteral("actions/view-rows"), tr("Show as rows with names"),
        [this]() { setRows(!m_view->rows()); });
    m_viewButton->setObjectName(QStringLiteral("paletteRows"));
    m_bar->addSearch(tr("Search colours"), [this](const QString &t) { m_view->setFilter(t); });
    kit::IconButton *more = m_bar->addRight(QStringLiteral("actions/more"), tr("Palette menu"));
    more->setObjectName(QStringLiteral("paletteMenu"));
    connect(more, &QToolButton::clicked, this, [this, more]() {
        showPaletteMenu(m_palette, more->mapToGlobal(QPoint(0, more->height())));
    });
    v->addWidget(m_bar);

    m_keepRow = new QWidget(this);
    m_keepRow->setObjectName(QStringLiteral("keepRow"));
    auto *keep = new QHBoxLayout(m_keepRow);
    keep->setContentsMargins(kit::px(8), kit::px(2), kit::px(8), kit::px(4));
    keep->setSpacing(kit::px(6));
    m_keepChip = new Chip(m_keepRow);
    keep->addWidget(m_keepChip);
    auto *keepButton = new QPushButton(tr("Keep in palette"), m_keepRow);
    keepButton->setObjectName(QStringLiteral("keepColour"));
    keepButton->setToolTip(tr("The colour you draw with is not in a palette. This adds it to the chosen one."));
    connect(keepButton, &QPushButton::clicked, this, [this]() { keepCurrentColour(); });
    keep->addWidget(keepButton, 1);
    m_keepRow->hide();
    v->addWidget(m_keepRow);

    m_scroll = new QScrollArea(this);
    m_scroll->setWidgetResizable(true);
    m_scroll->setFrameShape(QFrame::NoFrame);
    m_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_view = new PaletteView;
    m_scroll->setWidget(m_view);
    v->addWidget(m_scroll, 1);

    connect(m_view, &PaletteView::paletteChosen, this, &ColourPanel::setCurrentPalette);
    connect(m_view, &PaletteView::colourClicked, this, [this](Uid, ColorId id) {
        if (m_ctx.doc)
            m_ctx.doc->setCurrentColor(id);
    });
    connect(m_view, &PaletteView::colourActivated, this, &ColourPanel::openSwatchCard);
    connect(m_view, &PaletteView::addRequested, this, [this](Uid uid) {
        setCurrentPalette(uid);
        addColour(uid);
    });
    connect(m_view, &PaletteView::colourMenuRequested, this, &ColourPanel::showColourMenu);
    connect(m_view, &PaletteView::paletteMenuRequested, this, &ColourPanel::showPaletteMenu);
    connect(m_view, &PaletteView::paletteRenamed, this, [this](Uid uid, const QString &name) {
        colourops::renamePalette(m_ctx.doc, uid, name);
    });
    connect(m_view, &PaletteView::coloursMoved, this,
        [this](Uid from, const QVector<ColorId> &ids, Uid to, int index) {
            if (colourops::moveColours(m_ctx.doc, from, ids, to, index))
                setCurrentPalette(to);
        });
    connect(m_view, &PaletteView::paletteMoved, this,
        [this](Uid uid, int index) { colourops::movePaletteTo(m_ctx.doc, uid, index); });
    connect(m_view, &PaletteView::removeRequested, this, &ColourPanel::deleteColours);

    if (m_ctx.doc) {
        connect(m_ctx.doc, &Document::paletteChanged, this, &ColourPanel::refresh);
        connect(m_ctx.doc, &Document::documentReset, this, [this]() {
            m_palette = 0;
            refresh();
        });
        connect(m_ctx.doc, &Document::currentColorChanged, this, &ColourPanel::onCurrentColorChanged);
    }
    setRows(Preferences::instance()->value(QStringLiteral("colour/paletteRows"), false).toBool());
    refresh();
}

ColourPanel::~ColourPanel()
{
    // The cards belong to the window but call back into this panel.
    delete m_swatchCard;
    delete m_tintCard;
}

const Palette *ColourPanel::palette() const
{
    return m_ctx.doc ? m_ctx.doc->scene().palettes.findPalette(m_palette) : nullptr;
}

QColor ColourPanel::currentColour() const
{
    if (!m_ctx.doc)
        return Qt::black;
    const Swatch *s = m_ctx.doc->scene().palettes.resolve(m_ctx.doc->currentColor());
    return s ? s->representativeColor() : QColor(Qt::black);
}

void ColourPanel::refresh()
{
    if (!m_ctx.doc)
        return;
    const PaletteList &pl = m_ctx.doc->scene().palettes;
    if (!pl.findPalette(m_palette)) {
        // Prefer the palette that owns the current colour.
        m_palette = pl.palettes.isEmpty() ? 0 : pl.palettes.first().uid;
        for (const Palette &p : pl.palettes)
            if (p.indexOf(m_ctx.doc->currentColor()) >= 0) {
                m_palette = p.uid;
                break;
            }
    }
    refreshView();
    refreshKeepRow();
}

void ColourPanel::refreshView()
{
    QVector<Palette> list = m_ctx.doc->scene().palettes.palettes;
    // While the tint card is open the colours show what Apply would give.
    if (m_tintCard && !m_tintCard->isHidden() && !m_tint.isNoop())
        for (Palette &p : list)
            if (p.uid == m_palette) {
                const QSet<ColorId> &marked = m_view->selection();
                for (Swatch &s : p.swatches)
                    if (marked.size() < 2 || marked.contains(s.id))
                        s = colourops::tintSwatch(s, m_tint);
            }
    m_view->setPalettes(list);
    m_view->setChosenPalette(m_palette);
    m_view->setCurrentColour(m_ctx.doc->currentColor());
}

void ColourPanel::refreshKeepRow()
{
    const ColorId id = m_ctx.doc ? m_ctx.doc->currentColor() : 0;
    const bool free = isFreeColor(id) && !m_ctx.doc->scene().palettes.isEmpty();
    if (free) {
        static_cast<Chip *>(m_keepChip)->colour = currentColour();
        m_keepChip->update();
    }
    m_keepRow->setVisible(free);
}

void ColourPanel::setCurrentPalette(Uid uid)
{
    if (!m_ctx.doc || uid == m_palette || !m_ctx.doc->scene().palettes.findPalette(uid))
        return;
    m_palette = uid;
    m_view->setChosenPalette(uid);
}

void ColourPanel::onCurrentColorChanged(ColorId id)
{
    if (!m_ctx.doc)
        return;
    const Palette *p = palette();
    if (!p || p->indexOf(id) < 0)
        for (const Palette &q : m_ctx.doc->scene().palettes.palettes)
            if (q.indexOf(id) >= 0) {
                setCurrentPalette(q.uid);
                break;
            }
    m_view->setCurrentColour(id);
    refreshKeepRow();
}

void ColourPanel::setRows(bool rows)
{
    m_view->setRows(rows);
    m_viewButton->setIconName(rows ? QStringLiteral("actions/view-tiles") : QStringLiteral("actions/view-rows"));
    m_viewButton->setToolTip(rows ? tr("Show as tiles") : tr("Show as rows with names"));
    Preferences::instance()->setValue(QStringLiteral("colour/paletteRows"), rows);
}

void ColourPanel::message(const QString &text)
{
    if (auto *w = qobject_cast<QMainWindow *>(m_ctx.window); w && w->statusBar())
        w->statusBar()->showMessage(text, 4000);
}

QString ColourPanel::nothingDone(const QString &otherwise) const
{
    const Layer *l = m_ctx.doc->currentLayer();
    return l && l->isEffectivelyLocked() ? tr("The layer is locked.") : otherwise;
}

kit::Card *ColourPanel::card(QPointer<kit::Card> &slot)
{
    if (slot && slot->parentWidget() != window())
        delete slot; // The panel moved to another window
    if (!slot)
        slot = new kit::Card(this);
    return slot;
}

SwatchCard *ColourPanel::swatchCard() const
{
    return m_swatchCard ? qobject_cast<SwatchCard *>(m_swatchCard->content()) : nullptr;
}

void ColourPanel::openSwatchCard(Uid uid, ColorId id)
{
    const Palette *p = m_ctx.doc ? m_ctx.doc->scene().palettes.findPalette(uid) : nullptr;
    if (!p || !p->find(id))
        return;
    setCurrentPalette(uid);
    m_ctx.doc->setCurrentColor(id);
    auto *content = new SwatchCard(m_ctx.doc, uid, id);
    kit::Card *c = card(m_swatchCard);
    c->setContent(content);
    connect(content, &SwatchCard::gone, c, &kit::Card::dismiss, Qt::QueuedConnection);
    connect(content, &SwatchCard::resized, c, &kit::Card::adjust);
    connect(
        content, &SwatchCard::replaceRequested, this,
        [this, uid, c](ColorId from) {
            c->dismiss();
            replaceFrom(uid, from);
        },
        Qt::QueuedConnection);
    const QRect r = m_view->swatchRect(uid, id);
    const QRect anchor(m_view->mapTo(window(), r.topLeft()), r.size());
    c->openAt(anchor, Qt::LeftEdge);
}

void ColourPanel::showColourMenu(Uid uid, ColorId id, const QPoint &global)
{
    const Palette *p = m_ctx.doc->scene().palettes.findPalette(uid);
    const Swatch *s = p ? p->find(id) : nullptr;
    if (!s)
        return;
    Document *doc = m_ctx.doc;
    const int index = p->indexOf(id);
    const int last = int(p->swatches.size()) - 1;
    QVector<ColorId> marked(m_view->selection().begin(), m_view->selection().end());
    if (!marked.contains(id))
        marked = { id };
    QMenu menu(this);
    menu.addAction(tr("Edit..."), this, [this, uid, id]() { openSwatchCard(uid, id); });
    menu.addAction(tr("Copy as Hex"), this, [color = s->color]() {
        QApplication::clipboard()->setText(color.name(QColor::HexRgb).toUpper());
    });
    menu.addSeparator();
    menu.addAction(tr("Replace..."), this, [this, uid, id]() { replaceFrom(uid, id); });
    menu.addAction(tr("Link Drawings to This Colour"), this, [this, id]() {
        const int n = colourops::linkColours(m_ctx.doc, id);
        message(n ? tr("Linked %1 lines and fills.").arg(n) : nothingDone(tr("No free colour here equals this one.")));
    });
    menu.addAction(tr("Unlink Drawings from This Colour"), this, [this, id]() {
        const int n = colourops::unlinkColours(m_ctx.doc, id);
        message(n ? tr("Unlinked %1 lines and fills.").arg(n) : nothingDone(tr("Nothing here is linked to this colour.")));
    });
    menu.addSeparator();
    menu.addAction(tr("Duplicate"), this, [doc, uid, id]() { colourops::duplicateSwatch(doc, uid, id); });
    menu.addAction(s->isProtected ? tr("Unprotect") : tr("Protect"), this,
        [doc, uid, id, on = !s->isProtected]() { colourops::setSwatchProtected(doc, uid, id, on); });
    menu.addAction(tr("Move to Start"), this, [doc, uid, index]() { colourops::moveSwatch(doc, uid, index, 0); })
        ->setEnabled(index > 0);
    menu.addAction(tr("Move to End"), this,
            [doc, uid, index, last]() { colourops::moveSwatch(doc, uid, index, last); })
        ->setEnabled(index < last);
    menu.addSeparator();
    menu.addAction(marked.size() > 1 ? tr("Delete %1 Colours").arg(marked.size()) : tr("Delete"), this,
        [this, uid, marked]() { deleteColours(uid, marked); });
    menu.exec(global);
}

void ColourPanel::fillPaletteMenu(QMenu *menu)
{
    const bool several = m_ctx.doc->scene().palettes.palettes.size() > 1;
    const bool any = palette() != nullptr;
    menu->addAction(tr("New Palette"), this, [this]() { newPalette(); });
    menu->addAction(tr("Import..."), this, [this]() { importPalette(); });
    menu->addSeparator();
    menu->addAction(tr("Export..."), this, [this]() { exportPalette(); })->setEnabled(any);
    menu->addAction(tr("Duplicate"), this, [this]() { duplicatePalette(); })->setEnabled(any);
    QAction *clone = menu->addAction(tr("Clone for Day or Night"), this, [this]() { clonePalette(); });
    clone->setToolTip(tr("A copy that stands for the same colours: move it up to repaint the art with it."));
    clone->setEnabled(any);
    menu->addAction(tr("Tint..."), this, [this]() { openTintCard(); })->setEnabled(any);
    menu->addSeparator();
    menu->addAction(tr("Replace Colour..."), this,
        [this]() { replaceFrom(m_palette, m_ctx.doc->currentColor()); });
    menu->addAction(tr("Link Layer to the Palette"), this, [this]() {
        const int n = colourops::linkColours(m_ctx.doc);
        message(n ? tr("Linked %1 lines and fills.").arg(n)
                  : nothingDone(tr("No free colour here equals a palette colour.")));
    });
    menu->addAction(tr("Unlink Layer from the Palette"), this, [this]() {
        const int n = colourops::unlinkColours(m_ctx.doc);
        message(n ? tr("Unlinked %1 lines and fills.").arg(n)
                  : nothingDone(tr("Nothing here is linked to a palette.")));
    });
    menu->addAction(tr("Collect Colours of This Layer"), this, [this]() { collect(false); });
    menu->addAction(tr("Collect Colours of the Scene"), this, [this]() { collect(true); });
    menu->addSeparator();
    menu->addAction(tr("Delete Palette"), this, [this]() { deletePalette(); })->setEnabled(several);
    menu->setToolTipsVisible(true);
}

void ColourPanel::showPaletteMenu(Uid uid, const QPoint &global)
{
    if (!m_ctx.doc)
        return;
    if (uid)
        setCurrentPalette(uid);
    QMenu menu(this);
    fillPaletteMenu(&menu);
    menu.exec(global);
}

// --- Palette actions ---------------------------------------------------------
void ColourPanel::newPalette()
{
    const Uid u = colourops::addPalette(m_ctx.doc, tr("New Palette"));
    if (u) {
        setCurrentPalette(u);
        const QRect r = m_view->headerRect(u);
        m_scroll->ensureVisible(0, r.bottom() + kit::px(40), 0, kit::px(8));
    }
}

void ColourPanel::clonePalette()
{
    if (const Uid u = colourops::clonePalette(m_ctx.doc, m_palette))
        setCurrentPalette(u);
}

void ColourPanel::duplicatePalette()
{
    if (const Uid u = colourops::duplicatePalette(m_ctx.doc, m_palette))
        setCurrentPalette(u);
}

void ColourPanel::deletePalette()
{
    const PaletteList &pl = m_ctx.doc->scene().palettes;
    if (pl.palettes.size() <= 1)
        return;
    int idx = 0;
    for (int i = 0; i < pl.palettes.size(); ++i)
        if (pl.palettes[i].uid == m_palette)
            idx = i;
    const Uid next = pl.palettes[idx > 0 ? idx - 1 : 1].uid;
    colourops::removePalette(m_ctx.doc, m_palette);
    m_palette = next;
    refresh();
}

void ColourPanel::movePalette(int delta)
{
    colourops::movePalette(m_ctx.doc, m_palette, delta);
}

void ColourPanel::importPalette()
{
    const QString path = QFileDialog::getOpenFileName(this, tr("Import Palette"), QString(),
        tr("WiderPro palette (*.wppl);;All files (*)"));
    if (path.isEmpty())
        return;
    QString err;
    const Uid u = colourops::importPalette(m_ctx.doc, path, &err);
    if (!u) {
        QMessageBox::warning(this, tr("Import Palette"), err.isEmpty() ? tr("Import failed.") : err);
        return;
    }
    setCurrentPalette(u);
}

void ColourPanel::exportPalette()
{
    const Palette *p = palette();
    if (!p)
        return;
    QString path = QFileDialog::getSaveFileName(this, tr("Export Palette"), p->name + QStringLiteral(".wppl"),
        tr("WiderPro palette (*.wppl)"));
    if (path.isEmpty())
        return;
    if (!path.endsWith(QStringLiteral(".wppl"), Qt::CaseInsensitive))
        path += QStringLiteral(".wppl");
    QString err;
    if (!colourops::exportPalette(m_ctx.doc, m_palette, path, &err))
        QMessageBox::warning(this, tr("Export Palette"), err.isEmpty() ? tr("Export failed.") : err);
}

void ColourPanel::addColour(Uid uid)
{
    if (!m_ctx.doc || !m_ctx.doc->scene().palettes.findPalette(uid))
        return;
    m_view->setFolded(uid, false);
    const ColorId id = colourops::addSwatch(m_ctx.doc, uid, QString(), currentColour());
    if (!id)
        return;
    m_ctx.doc->setCurrentColor(id);
    setCurrentPalette(uid);
    const QRect r = m_view->swatchRect(uid, id);
    if (!r.isNull())
        m_scroll->ensureVisible(0, r.center().y(), 0, r.height());
}

bool ColourPanel::keepCurrentColour()
{
    if (!m_ctx.doc || !isFreeColor(m_ctx.doc->currentColor()) || !palette())
        return false;
    addColour(m_palette);
    return true;
}

void ColourPanel::sortBy(colourops::SortBy by)
{
    colourops::sortPalette(m_ctx.doc, m_palette, by);
}

void ColourPanel::deleteColours(Uid uid, const QVector<ColorId> &ids)
{
    colourops::removeColours(m_ctx.doc, uid, ids);
}

void ColourPanel::replaceFrom(Uid uid, ColorId id)
{
    if (!m_ctx.doc || !m_ctx.doc->scene().palettes.resolve(id))
        return;
    QRect r = m_view->swatchRect(uid, id);
    QWidget *host = m_view;
    if (r.isNull()) {
        host = m_bar;
        r = m_bar->rect();
    }
    openReplaceColourCard(m_ctx.doc, window(), QRect(host->mapTo(window(), r.topLeft()), r.size()), id);
}

void ColourPanel::collect(bool scene)
{
    const Uid uid = colourops::collectIntoPalette(
        m_ctx.doc, scene ? colourops::Scope::Scene : colourops::Scope::Layer);
    if (uid)
        setCurrentPalette(uid);
    else
        message(tr("No colours here that are not in a palette already."));
}

// --- Tint ---------------------------------------------------------------------
void ColourPanel::setTintParams(const colourops::TintParams &p)
{
    m_tint = p;
    refreshView();
}

void ColourPanel::openTintCard()
{
    if (!m_ctx.doc || !palette())
        return;
    kit::Card *c = card(m_tintCard);
    m_tint = colourops::TintParams { m_tint.tint };
    auto *form = new OptionsForm;
    form->setFixedWidth(kit::px(232));
    form->addColor(tr("Colour"), m_tint.tint, [this](const QColor &colour) {
        m_tint.tint = colour;
        refreshView();
    });
    auto slider = [&](const QString &label, double min, double max, const QString &suffix,
                      double colourops::TintParams::*member) {
        form->addSlider(
            label, min, max, m_tint.*member, 0,
            [this, member](double val) {
                m_tint.*member = val;
                refreshView();
            },
            suffix);
    };
    slider(tr("Amount"), 0, 100, QStringLiteral("%"), &colourops::TintParams::amount);
    slider(tr("Hue"), -180, 180, QStringLiteral("\u00b0"), &colourops::TintParams::hueShift);
    slider(tr("Saturation"), -100, 100, QStringLiteral("%"), &colourops::TintParams::saturationShift);
    slider(tr("Value"), -100, 100, QStringLiteral("%"), &colourops::TintParams::valueShift);
    form->addNote(m_view->selection().size() >= 2
            ? tr("Changes the %1 marked colours.").arg(m_view->selection().size())
            : tr("Changes the whole palette. Ctrl or Shift click colours first to change only those."));
    auto *apply = new QPushButton(tr("Apply Tint"));
    apply->setObjectName(QStringLiteral("applyTint"));
    connect(apply, &QPushButton::clicked, this, [this]() {
        applyTint();
        if (m_tintCard)
            m_tintCard->dismiss();
    });
    form->addFullWidthWidget(apply);
    c->setContent(form);
    connect(c, &kit::Card::closed, this, &ColourPanel::refresh, Qt::UniqueConnection);
    c->openAt(m_bar, Qt::LeftEdge);
}

int ColourPanel::applyTint()
{
    if (m_tint.isNoop())
        return 0;
    QSet<ColorId> ids;
    if (m_view->selection().size() >= 2)
        ids = m_view->selection();
    const colourops::TintParams used = m_tint;
    m_tint = colourops::TintParams { used.tint };
    const int n = colourops::applyTint(m_ctx.doc, m_palette, ids, used);
    refresh();
    return n;
}

WP_REGISTER_PANEL({ "colour", QT_TRANSLATE_NOOP("wp::Panels", "Palettes"), Qt::RightDockWidgetArea,
    true, 30, "right-bottom", [](const AppContext &ctx, QWidget *parent) -> QWidget * {
        return new ColourPanel(ctx, parent);
    } })

} // namespace wp
