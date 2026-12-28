#include "panels/colour/ColourPanel.h"

#include "app/Theme.h"
#include "tools/ToolManager.h"
#include "widgets/OptionsForm.h"
#include "widgets/colour/ColourEditor.h"
#include "widgets/colour/SwatchView.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QListWidget>
#include <QMainWindow>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QPixmap>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QStatusBar>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>

namespace wp {

namespace {

QPixmap colourPixmap(const Swatch &s, int size)
{
    QPixmap pm(size, size);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(QColor(0, 0, 0, 90), 1));
    p.setBrush(s.brush(QRectF(0, 0, size, size)));
    p.drawRoundedRect(QRectF(0.5, 0.5, size - 1, size - 1), 3, 3);
    return pm;
}

} // namespace

ColourPanel::ColourPanel(const AppContext &ctx, QWidget *parent)
    : QWidget(parent)
    , m_ctx(ctx)
{
    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    m_scroll = new QScrollArea(this);
    m_scroll->setWidgetResizable(true);
    m_scroll->setFrameShape(QFrame::NoFrame);
    m_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    outer->addWidget(m_scroll);

    auto *content = new QWidget;
    auto *v = new QVBoxLayout(content);
    v->setContentsMargins(10, 8, 10, 10);
    v->setSpacing(6);
    m_scroll->setWidget(content);

    // --- Palettes ---------------------------------------------------------
    auto *palButtons = new QWidget;
    auto *pb = new QHBoxLayout(palButtons);
    pb->setContentsMargins(0, 0, 0, 0);
    pb->setSpacing(0);
    auto *addBtn = makeButton(QStringLiteral("actions/add"), tr("+"), tr("New palette"));
    connect(addBtn, &QToolButton::clicked, this, [this]() { newPalette(); });
    pb->addWidget(addBtn);
    m_upBtn = makeButton(QStringLiteral("actions/prev"), QStringLiteral("\u2191"),
        tr("Raise priority (palettes at the top win when ids match)"));
    connect(m_upBtn, &QToolButton::clicked, this, [this]() { movePalette(-1); });
    pb->addWidget(m_upBtn);
    m_downBtn = makeButton(QStringLiteral("actions/next"), QStringLiteral("\u2193"), tr("Lower priority"));
    connect(m_downBtn, &QToolButton::clicked, this, [this]() { movePalette(1); });
    pb->addWidget(m_downBtn);
    auto *more = makeButton(QStringLiteral("actions/more"), QStringLiteral("..."), tr("Palette menu"));
    more->setPopupMode(QToolButton::InstantPopup);
    auto *menu = new QMenu(more);
    menu->addAction(tr("New Palette"), this, [this]() { newPalette(); });
    menu->addAction(tr("Clone Palette"), this, [this]() { clonePalette(); })
        ->setToolTip(tr("Same colour ids: use for day/night variants"));
    menu->addAction(tr("Duplicate Palette"), this, [this]() { duplicatePalette(); })
        ->setToolTip(tr("Same colours with new ids"));
    menu->addAction(tr("Rename Palette"), this, [this]() {
        for (int i = 0; i < m_paletteList->count(); ++i)
            if (m_paletteList->item(i)->data(Qt::UserRole).toULongLong() == m_palette)
                m_paletteList->editItem(m_paletteList->item(i));
    });
    menu->addAction(tr("Delete Palette"), this, [this]() { deletePalette(); });
    menu->addSeparator();
    menu->addAction(tr("Import Palette..."), this, [this]() { importPalette(); });
    menu->addAction(tr("Export Palette..."), this, [this]() { exportPalette(); });
    menu->addSeparator();
    menu->addAction(tr("Tint..."), this, [this]() {
        m_tintToggle->setChecked(true);
        m_scroll->ensureWidgetVisible(m_tintBody);
    });
    menu->addAction(tr("Recolour Drawings..."), this, [this]() { showRecolourDialog(); });
    more->setMenu(menu);
    connect(menu, &QMenu::aboutToShow, this, [menu]() {
        for (QAction *a : menu->actions())
            if (!a->toolTip().isEmpty())
                a->setStatusTip(a->toolTip());
    });
    menu->setToolTipsVisible(true);

    auto *clone = makeButton(QStringLiteral("actions/clone"), tr("C"),
        tr("Clone palette: same colour ids, for day/night variants"));
    connect(clone, &QToolButton::clicked, this, [this]() { clonePalette(); });
    pb->insertWidget(1, clone);
    m_delBtn = makeButton(QStringLiteral("actions/remove"), tr("-"), tr("Delete palette"));
    connect(m_delBtn, &QToolButton::clicked, this, [this]() { deletePalette(); });
    pb->insertWidget(2, m_delBtn);
    pb->addStretch(1);
    pb->addWidget(more);
    v->addWidget(sectionHeader(tr("Palettes"), palButtons));

    m_paletteList = new QListWidget;
    m_paletteList->setEditTriggers(
        QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed);
    m_paletteList->setUniformItemSizes(true);
    m_paletteList->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    m_paletteList->setToolTip(tr("Palettes in priority order: the top palette wins"));
    connect(m_paletteList, &QListWidget::currentItemChanged, this,
        [this](QListWidgetItem *cur, QListWidgetItem *) {
            if (m_updating || !cur)
                return;
            setCurrentPalette(cur->data(Qt::UserRole).toULongLong());
        });
    connect(m_paletteList, &QListWidget::itemChanged, this, [this](QListWidgetItem *it) {
        if (m_updating)
            return;
        colourops::renamePalette(m_ctx.doc, it->data(Qt::UserRole).toULongLong(), it->text());
        refreshPalettes();
    });
    v->addWidget(m_paletteList);

    // --- Swatches ---------------------------------------------------------
    auto *swButtons = new QWidget;
    auto *sb = new QHBoxLayout(swButtons);
    sb->setContentsMargins(0, 0, 0, 0);
    sb->setSpacing(0);
    m_gridBtn = makeButton(QStringLiteral("actions/swatch-add"), tr("Grid"), tr("Grid view"));
    m_gridBtn->setIcon(QIcon());
    m_gridBtn->setText(tr("Grid"));
    m_gridBtn->setCheckable(true);
    m_gridBtn->setChecked(true);
    m_listBtn = makeButton(QStringLiteral("actions/more"), tr("List"), tr("List view"));
    m_listBtn->setIcon(QIcon());
    m_listBtn->setText(tr("List"));
    m_listBtn->setCheckable(true);
    connect(m_gridBtn, &QToolButton::clicked, this, [this]() { setListMode(false); });
    connect(m_listBtn, &QToolButton::clicked, this, [this]() { setListMode(true); });
    sb->addWidget(m_gridBtn);
    sb->addWidget(m_listBtn);
    auto *addSw = makeButton(QStringLiteral("actions/swatch-add"), tr("+"),
        tr("Add a swatch from the editor colour"));
    connect(addSw, &QToolButton::clicked, this, [this]() { addSwatchFromEditor(); });
    sb->addWidget(addSw);
    v->addWidget(sectionHeader(tr("Swatches"), swButtons));

    m_swatches = new SwatchView;
    v->addWidget(m_swatches);
    connect(m_swatches, &SwatchView::swatchClicked, this, [this](ColorId id) {
        if (m_ctx.doc)
            m_ctx.doc->setCurrentColor(id);
    });
    connect(m_swatches, &SwatchView::swatchDoubleClicked, this, [this](ColorId id) {
        if (m_ctx.doc)
            m_ctx.doc->setCurrentColor(id);
        m_scroll->ensureWidgetVisible(m_editor);
        m_editor->setFocus();
    });
    connect(m_swatches, &SwatchView::contextMenuRequested, this, &ColourPanel::onSwatchContext);
    connect(m_swatches, &SwatchView::moveRequested, this, [this](int from, int to) {
        colourops::moveSwatch(m_ctx.doc, m_palette, from, to);
    });
    connect(m_swatches, &SwatchView::deleteRequested, this, [this](ColorId id) {
        colourops::deleteSwatch(m_ctx.doc, m_palette, id);
    });
    connect(m_swatches, &SwatchView::selectionChanged, this, [this]() {
        updateTintNote();
        if (m_tintPreview && !m_tint.isNoop())
            refreshSwatches();
    });

    // --- Editor -----------------------------------------------------------
    v->addWidget(sectionHeader(tr("Colour")));
    m_editor = new ColourEditor;
    m_editor->setMinimumHeight(300);
    v->addWidget(m_editor);
    connect(m_editor, &ColourEditor::edited, this, &ColourPanel::onEditorEdited);
    connect(m_editor, &ColourEditor::interactionFinished, this, [this]() { ++m_editSerial; });
    connect(m_editor, &ColourEditor::eyedropperRequested, this, [this]() {
        if (m_ctx.tools && m_ctx.tools->tool(QStringLiteral("dropper")))
            m_ctx.tools->setCurrentTool(QStringLiteral("dropper"));
    });

    // --- Tint -------------------------------------------------------------
    m_tintToggle = new QToolButton;
    m_tintToggle->setText(tr("TINT"));
    m_tintToggle->setCheckable(true);
    m_tintToggle->setAutoRaise(true);
    m_tintToggle->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_tintToggle->setArrowType(Qt::RightArrow);
    m_tintToggle->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    {
        QFont f = m_tintToggle->font();
        f.setPointSizeF(f.pointSizeF() * 0.85);
        f.setBold(true);
        m_tintToggle->setFont(f);
    }
    v->addWidget(m_tintToggle);

    auto *form = new OptionsForm;
    form->layout()->setContentsMargins(0, 2, 0, 0);
    m_tintBody = form;
    m_tintBody->setVisible(false);
    v->addWidget(m_tintBody);
    form->addColor(tr("Colour"), m_tint.tint, [this](const QColor &c) {
        colourops::TintParams p = m_tint;
        p.tint = c;
        setTintParams(p);
    });
    auto slider = [&](const QString &label, double min, double max, const QString &suffix,
                      double colourops::TintParams::*member) {
        SliderSpin *s = form->addSlider(
            label, min, max, 0, 0,
            [this, member](double val) {
                colourops::TintParams p = m_tint;
                p.*member = val;
                m_tint = p;
                updateTintNote();
                if (m_tintPreview)
                    refreshSwatches();
            },
            suffix);
        m_tintSliders.push_back(s);
    };
    slider(tr("Amount"), 0, 100, QStringLiteral("%"), &colourops::TintParams::amount);
    slider(tr("Hue"), -180, 180, QStringLiteral("°"), &colourops::TintParams::hueShift);
    slider(tr("Saturation"), -100, 100, QStringLiteral("%"),
        &colourops::TintParams::saturationShift);
    slider(tr("Value"), -100, 100, QStringLiteral("%"), &colourops::TintParams::valueShift);
    form->addCheck(tr("Preview"), true, [this](bool on) { setTintPreview(on); });
    m_tintNote = form->addNote(QString());
    auto *btnRow = new QWidget;
    auto *bl = new QHBoxLayout(btnRow);
    bl->setContentsMargins(0, 0, 0, 0);
    auto *apply = new QPushButton(tr("Apply"));
    auto *reset = new QPushButton(tr("Reset"));
    bl->addWidget(apply, 1);
    bl->addWidget(reset);
    form->addFullWidthWidget(btnRow);
    connect(apply, &QPushButton::clicked, this, [this]() { applyTint(); });
    connect(reset, &QPushButton::clicked, this, [this]() {
        colourops::TintParams p;
        p.tint = m_tint.tint;
        setTintParams(p);
    });
    connect(m_tintToggle, &QToolButton::toggled, this, [this](bool on) {
        m_tintBody->setVisible(on);
        m_tintToggle->setArrowType(on ? Qt::DownArrow : Qt::RightArrow);
        refreshSwatches();
    });
    v->addStretch(1);

    // --- Document signals ---------------------------------------------------
    if (m_ctx.doc) {
        connect(m_ctx.doc, &Document::paletteChanged, this, &ColourPanel::refresh);
        connect(m_ctx.doc, &Document::documentReset, this, [this]() {
            m_palette = 0;
            refresh();
        });
        connect(m_ctx.doc, &Document::currentColorChanged, this, &ColourPanel::onCurrentColorChanged);
    }
    refresh();
}

QToolButton *ColourPanel::makeButton(
    const QString &iconName, const QString &fallback, const QString &tip)
{
    auto *b = new QToolButton(this);
    b->setAutoRaise(true);
    b->setIcon(icon(iconName));
    if (b->icon().isNull()) {
        b->setText(fallback);
        b->setToolButtonStyle(Qt::ToolButtonTextOnly);
    }
    b->setToolTip(tip);
    return b;
}

QWidget *ColourPanel::sectionHeader(const QString &title, QWidget *trailing)
{
    auto *w = new QWidget(this);
    auto *l = new QHBoxLayout(w);
    l->setContentsMargins(0, 6, 0, 0);
    l->setSpacing(4);
    auto *label = new QLabel(title.toUpper(), w);
    label->setProperty("dim", true);
    QFont f = label->font();
    f.setPointSizeF(f.pointSizeF() * 0.85);
    f.setBold(true);
    f.setLetterSpacing(QFont::AbsoluteSpacing, 0.6);
    label->setFont(f);
    l->addWidget(label);
    l->addStretch(1);
    if (trailing)
        l->addWidget(trailing);
    return w;
}

const Palette *ColourPanel::palette() const
{
    return m_ctx.doc ? m_ctx.doc->scene().palettes.findPalette(m_palette) : nullptr;
}

void ColourPanel::refresh()
{
    if (!m_ctx.doc)
        return;
    const PaletteList &pl = m_ctx.doc->scene().palettes;
    if (!pl.findPalette(m_palette)) {
        // Prefer the palette that owns the current colour.
        Palette *o = const_cast<PaletteList &>(pl).paletteOf(m_ctx.doc->currentColor());
        m_palette = o ? o->uid : (pl.palettes.isEmpty() ? 0 : pl.palettes.first().uid);
    }
    refreshPalettes();
    refreshSwatches();
    loadEditor();
}

void ColourPanel::refreshPalettes()
{
    const PaletteList &pl = m_ctx.doc->scene().palettes;
    m_updating = true;
    m_paletteList->clear();
    for (const Palette &p : pl.palettes) {
        auto *it = new QListWidgetItem(p.name);
        it->setData(Qt::UserRole, qulonglong(p.uid));
        it->setToolTip(tr("%1 colours").arg(p.swatches.size()));
        it->setFlags(it->flags() | Qt::ItemIsEditable);
        m_paletteList->addItem(it);
        if (p.uid == m_palette)
            m_paletteList->setCurrentItem(it);
    }
    const int rows = std::clamp(int(pl.palettes.size()), 1, 4);
    m_paletteList->setFixedHeight(rows * 24 + 6);
    m_updating = false;
    const int idx = [&]() {
        for (int i = 0; i < pl.palettes.size(); ++i)
            if (pl.palettes[i].uid == m_palette)
                return i;
        return -1;
    }();
    m_upBtn->setEnabled(idx > 0);
    m_downBtn->setEnabled(idx >= 0 && idx < pl.palettes.size() - 1);
    m_delBtn->setEnabled(pl.palettes.size() > 1);
}

void ColourPanel::refreshSwatches()
{
    const Palette *p = palette();
    QVector<Swatch> list = p ? p->swatches : QVector<Swatch>();
    if (m_tintPreview && m_tintToggle && m_tintToggle->isChecked() && !m_tint.isNoop()) {
        const QSet<ColorId> &sel = m_swatches->selection();
        for (Swatch &s : list)
            if (sel.size() < 2 || sel.contains(s.id))
                s = colourops::tintSwatch(s, m_tint);
    }
    m_swatches->setSwatches(list);
    m_swatches->setCurrent(m_ctx.doc->currentColor());
    updateTintNote();
}

void ColourPanel::loadEditor()
{
    const Palette *p = palette();
    const Swatch *s = p ? p->find(m_ctx.doc->currentColor()) : nullptr;
    if (!s && p && !p->swatches.isEmpty() && m_ctx.doc->currentColor() == 0)
        s = &p->swatches.first(); // Nothing selected yet: show the first swatch
    m_editor->setEditingEnabled(s != nullptr);
    if (s) {
        m_updating = true;
        m_editor->setSwatch(*s);
        m_updating = false;
    }
}

void ColourPanel::setCurrentPalette(Uid uid)
{
    if (uid == m_palette || !m_ctx.doc->scene().palettes.findPalette(uid))
        return;
    m_palette = uid;
    refreshPalettes();
    refreshSwatches();
    loadEditor();
}

void ColourPanel::onCurrentColorChanged(ColorId id)
{
    if (!m_ctx.doc)
        return;
    const Palette *p = palette();
    if (!p || p->indexOf(id) < 0) {
        const PaletteList &pl = m_ctx.doc->scene().palettes;
        for (const Palette &q : pl.palettes)
            if (q.indexOf(id) >= 0) {
                m_palette = q.uid;
                refreshPalettes();
                break;
            }
    }
    m_swatches->setCurrent(id);
    refreshSwatches();
    loadEditor();
}

void ColourPanel::onEditorEdited(const Swatch &s, bool)
{
    if (m_updating || !m_ctx.doc || s.id == 0)
        return;
    const QString key = QStringLiteral("colour-edit-%1-%2").arg(s.id).arg(m_editSerial);
    colourops::setSwatchLook(m_ctx.doc, m_palette, s, key);
}

void ColourPanel::onSwatchContext(ColorId id, const QPoint &globalPos)
{
    const Palette *p = palette();
    if (!p)
        return;
    QMenu menu(this);
    const Swatch *s = id ? p->find(id) : nullptr;
    if (!s) {
        menu.addAction(tr("Add Swatch"), this, [this]() { addSwatchFromEditor(); });
        menu.exec(globalPos);
        return;
    }
    const int index = p->indexOf(id);
    const Uid pal = m_palette;
    Document *doc = m_ctx.doc;
    menu.addAction(tr("Rename..."), this, [this, pal, id, name = s->name]() {
        bool ok = false;
        const QString n = QInputDialog::getText(
            this, tr("Rename Colour"), tr("Name:"), QLineEdit::Normal, name, &ok);
        if (ok)
            colourops::renameSwatch(m_ctx.doc, pal, id, n);
    });
    menu.addAction(tr("Duplicate"), this, [doc, pal, id]() { colourops::duplicateSwatch(doc, pal, id); });
    menu.addAction(s->isProtected ? tr("Unprotect") : tr("Protect"), this,
        [doc, pal, id, on = !s->isProtected]() { colourops::setSwatchProtected(doc, pal, id, on); });
    menu.addSeparator();
    QAction *toStart = menu.addAction(
        tr("Move to Start"), this, [doc, pal, index]() { colourops::moveSwatch(doc, pal, index, 0); });
    toStart->setEnabled(index > 0);
    const int last = int(p->swatches.size()) - 1;
    QAction *toEnd = menu.addAction(
        tr("Move to End"), this, [doc, pal, index, last]() { colourops::moveSwatch(doc, pal, index, last); });
    toEnd->setEnabled(index < last);
    menu.addSeparator();
    menu.addAction(tr("Delete"), this, [doc, pal, id]() { colourops::deleteSwatch(doc, pal, id); });
    menu.exec(globalPos);
}

// --- Palette actions ---------------------------------------------------------
void ColourPanel::newPalette()
{
    const Uid u = colourops::addPalette(m_ctx.doc, tr("New Palette"));
    if (u)
        setCurrentPalette(u);
}

void ColourPanel::clonePalette()
{
    const Uid u = colourops::clonePalette(m_ctx.doc, m_palette);
    if (u)
        setCurrentPalette(u);
}

void ColourPanel::duplicatePalette()
{
    const Uid u = colourops::duplicatePalette(m_ctx.doc, m_palette);
    if (u)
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
    colourops::deletePalette(m_ctx.doc, m_palette);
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

void ColourPanel::addSwatchFromEditor()
{
    const Palette *p = palette();
    if (!p)
        return;
    QColor c = m_editor->isEnabled() ? m_editor->color() : QColor(Qt::black);
    const ColorId id = colourops::addSwatch(m_ctx.doc, m_palette, QString(), c);
    if (id)
        m_ctx.doc->setCurrentColor(id);
}

void ColourPanel::setListMode(bool list)
{
    m_swatches->setMode(list ? SwatchView::Mode::List : SwatchView::Mode::Grid);
    m_gridBtn->setChecked(!list);
    m_listBtn->setChecked(list);
}

// --- Tint ---------------------------------------------------------------------
void ColourPanel::setTintParams(const colourops::TintParams &p)
{
    m_tint = p;
    if (m_tintSliders.size() == 4) {
        m_tintSliders[0]->setValue(p.amount);
        m_tintSliders[1]->setValue(p.hueShift);
        m_tintSliders[2]->setValue(p.saturationShift);
        m_tintSliders[3]->setValue(p.valueShift);
    }
    refreshSwatches();
}

void ColourPanel::setTintPreview(bool on)
{
    m_tintPreview = on;
    refreshSwatches();
}

void ColourPanel::updateTintNote()
{
    if (!m_tintNote)
        return;
    const int n = m_swatches->selection().size();
    m_tintNote->setText(n >= 2 ? tr("Applies to %1 selected swatches.").arg(n)
                               : tr("Applies to the whole palette. Ctrl/Shift-click swatches to "
                                    "tint only some."));
    m_tintNote->setProperty("dim", true);
}

int ColourPanel::applyTint()
{
    if (m_tint.isNoop())
        return 0;
    QSet<ColorId> ids;
    if (m_swatches->selection().size() >= 2)
        ids = m_swatches->selection();
    const int n = colourops::applyTint(m_ctx.doc, m_palette, ids, m_tint);
    colourops::TintParams p;
    p.tint = m_tint.tint;
    setTintParams(p);
    return n;
}

// --- Recolour -------------------------------------------------------------------
void ColourPanel::showRecolourDialog()
{
    Document *doc = m_ctx.doc;
    if (!doc)
        return;
    const PaletteList &pl = doc->scene().palettes;
    const ColorId from = doc->currentColor();
    const Swatch *fromSw = pl.resolve(from);
    if (!fromSw) {
        QMessageBox::information(this, tr("Recolour Drawings"), tr("Select the colour to replace first."));
        return;
    }
    QDialog dlg(this);
    dlg.setWindowTitle(tr("Recolour Drawings"));
    auto *form = new QFormLayout(&dlg);
    auto *fromRow = new QWidget;
    auto *fr = new QHBoxLayout(fromRow);
    fr->setContentsMargins(0, 0, 0, 0);
    auto *chip = new QLabel;
    chip->setPixmap(colourPixmap(*fromSw, 20));
    fr->addWidget(chip);
    fr->addWidget(new QLabel(fromSw->name), 1);
    form->addRow(tr("Replace"), fromRow);
    auto *to = new QComboBox;
    for (const Palette &p : pl.palettes)
        for (const Swatch &s : p.swatches)
            if (s.id != from)
                to->addItem(QIcon(colourPixmap(s, 16)),
                    pl.palettes.size() > 1 ? QStringLiteral("%1 / %2").arg(p.name, s.name) : s.name,
                    qulonglong(s.id));
    form->addRow(tr("With"), to);
    auto *layerOnly = new QCheckBox(tr("Current layer only"));
    form->addRow(QString(), layerOnly);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    buttons->button(QDialogButtonBox::Ok)->setText(tr("Recolour"));
    buttons->button(QDialogButtonBox::Ok)->setEnabled(to->count() > 0);
    connect(buttons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    form->addRow(buttons);
    if (dlg.exec() != QDialog::Accepted || to->currentIndex() < 0)
        return;
    const int n = colourops::recolourDrawings(
        doc, from, to->currentData().toULongLong(), layerOnly->isChecked());
    const QString msg = n > 0 ? tr("Recoloured %n drawing(s).", nullptr, n)
                              : tr("No drawings use that colour.");
    if (m_ctx.window && m_ctx.window->statusBar())
        m_ctx.window->statusBar()->showMessage(msg, 4000);
}

WP_REGISTER_PANEL({ "colour", QT_TRANSLATE_NOOP("wp::Panels", "Palettes"), Qt::RightDockWidgetArea,
    true, 30, "right-bottom", [](const AppContext &ctx, QWidget *parent) -> QWidget * {
        return new ColourPanel(ctx, parent);
    } })

} // namespace wp
