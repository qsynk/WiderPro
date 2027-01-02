#include "widgets/KeyUtil.h"
#include "panels/layers/SubLayersWidget.h"

#include "app/Theme.h"
#include "widgets/OptionsForm.h"

#include <QAction>
#include <QContextMenuEvent>
#include <QCoreApplication>
#include <QFontMetrics>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <functional>

namespace wp {

namespace {

    constexpr int kPad = 8;
    constexpr int kButton = 22;
    constexpr int kIcon = 16;

    // Front to back, as shown in the list.
    const ArtLayer kFrontToBack[] = { ArtLayer::Overlay, ArtLayer::Line, ArtLayer::Colour,
        ArtLayer::Underlay };

    QString roleIconName(SubLayerDef::Role role)
    {
        switch (role) {
        case SubLayerDef::Role::Rough:
            return QStringLiteral("layers/rough");
        case SubLayerDef::Role::ColourTrace:
            return QStringLiteral("layers/trace");
        case SubLayerDef::Role::Notes:
            return QStringLiteral("layers/notes");
        case SubLayerDef::Role::ColorizeMask:
            return QStringLiteral("layers/trace");
        case SubLayerDef::Role::Normal:
            break;
        }
        return QStringLiteral("layers/sublayer");
    }

    QString modeIconName(ArtMode mode)
    {
        return mode == ArtMode::Bitmap ? QStringLiteral("actions/bitmap")
                                       : QStringLiteral("layers/vector");
    }

    QString modeName(ArtMode mode)
    {
        return mode == ArtMode::Bitmap ? QCoreApplication::translate("wp::SubLayers", "Bitmap")
                                       : QCoreApplication::translate("wp::SubLayers", "Vector");
    }

    QToolButton *flatButton(QWidget *parent, const QString &iconName, const QString &tip)
    {
        auto *b = new QToolButton(parent);
        b->setAutoRaise(true);
        b->setFixedSize(26, 26);
        b->setIconSize(QSize(20, 20));
        b->setIcon(icon(iconName));
        b->setToolTip(tip);
        b->setFocusPolicy(Qt::NoFocus);
        return b;
    }

} // namespace

const std::vector<SubLayerPreset> &subLayerPresets()
{
    static const std::vector<SubLayerPreset> presets = {
        { QT_TRANSLATE_NOOP("wp::SubLayers", "Rough"), SubLayerDef::Role::Rough, ArtLayer::Line,
            ArtMode::Bitmap, 0.5 },
        { QT_TRANSLATE_NOOP("wp::SubLayers", "Clean"), SubLayerDef::Role::Normal, ArtLayer::Line,
            ArtMode::Bitmap, 1.0 },
        { QT_TRANSLATE_NOOP("wp::SubLayers", "Colour Trace"), SubLayerDef::Role::ColourTrace,
            ArtLayer::Colour, ArtMode::Bitmap, 1.0 },
        { QT_TRANSLATE_NOOP("wp::SubLayers", "Shadow"), SubLayerDef::Role::Normal, ArtLayer::Colour,
            ArtMode::Bitmap, 1.0 },
        // Notes stay vector: the Annotate tool writes vector marks into them.
        { QT_TRANSLATE_NOOP("wp::SubLayers", "Notes"), SubLayerDef::Role::Notes, ArtLayer::Overlay,
            ArtMode::Vector, 1.0 },
    };
    return presets;
}

Uid addSubLayerPreset(Document *doc, Uid layer, int index)
{
    const auto &presets = subLayerPresets();
    Layer *l = doc ? doc->scene().findLayer(layer) : nullptr;
    if (!l || !l->isDrawingLayer() || index < 0 || index >= int(presets.size()))
        return 0;
    const SubLayerPreset &p = presets[size_t(index)];
    const QString name = QCoreApplication::translate("wp::SubLayers", p.name);
    doc->beginMacro(QCoreApplication::translate("wp::SubLayers", "Add Sub-Layer"));
    const Uid uid = doc->addSubLayer(layer, name, p.role, p.anchor, p.mode);
    if (uid && p.opacity < 1.0) {
        const double opacity = p.opacity;
        doc->modifySubLayer(
            layer, uid, QCoreApplication::translate("wp::SubLayers", "Sub-Layer Opacity"),
            [opacity](SubLayerDef &d) { d.opacity = opacity; });
    }
    doc->endMacro();
    if (uid)
        doc->setCurrentSubLayer(uid);
    return uid;
}

// ---------------------------------------------------------------------------------------
// SubLayersList

SubLayersList::SubLayersList(Document *doc, QWidget *parent)
    : QWidget(parent)
    , m_doc(doc)
{
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    m_editor = new QLineEdit(this);
    m_editor->hide();
    m_editor->installEventFilter(this);
    connect(m_editor, &QLineEdit::editingFinished, this, [this]() { endRename(true); });
    connect(ThemeNotifier::instance(), &ThemeNotifier::themeChanged, this, [this]() { update(); });
    if (!m_doc)
        return;
    connect(m_doc, &Document::documentReset, this, &SubLayersList::rebuild);
    connect(m_doc, &Document::layersChanged, this, &SubLayersList::rebuild);
    connect(m_doc, &Document::layerChanged, this, [this](Uid uid) {
        if (m_doc && uid == m_doc->currentLayerUid())
            rebuild();
    });
    connect(m_doc, &Document::currentLayerChanged, this, [this](Uid) { rebuild(); });
    connect(m_doc, &Document::currentArtLayerChanged, this, [this](ArtLayer) { update(); });
    connect(m_doc, &Document::currentSubLayerChanged, this, [this](Uid) {
        update();
        emit currentTargetChanged();
    });
    rebuild();
}

void SubLayersList::rebuild()
{
    endRename(false);
    m_rows.clear();
    const Layer *l = m_doc ? m_doc->currentLayer() : nullptr;
    if (l && l->isDrawingLayer()) {
        for (ArtLayer art : kFrontToBack) {
            for (int i = int(l->subLayers.size()) - 1; i >= 0; --i) {
                if (l->subLayers[i].anchor == art)
                    m_rows.push_back({ false, art, l->subLayers[i].uid });
            }
            m_rows.push_back({ true, art, 0 });
        }
    }
    setFixedHeight(std::max(kRowHeight * 2, int(m_rows.size()) * kRowHeight));
    updateGeometry();
    update();
    emit currentTargetChanged();
}

QSize SubLayersList::sizeHint() const
{
    return QSize(180, std::max(1, int(m_rows.size()) * kRowHeight));
}

QSize SubLayersList::minimumSizeHint() const
{
    return QSize(120, std::max(1, int(m_rows.size()) * kRowHeight));
}

int SubLayersList::currentRow() const
{
    if (!m_doc)
        return -1;
    const Uid sub = m_doc->currentSubLayer();
    for (int i = 0; i < rowCount(); ++i) {
        const Row &r = m_rows[size_t(i)];
        if (sub ? (!r.isArt && r.uid == sub) : (r.isArt && r.art == m_doc->currentArtLayer()))
            return i;
    }
    return -1;
}

void SubLayersList::activateRow(int row)
{
    if (!m_doc || row < 0 || row >= rowCount())
        return;
    const Row r = m_rows[size_t(row)];
    if (r.isArt) {
        m_doc->setCurrentArtLayer(r.art);
        m_doc->setCurrentSubLayer(0);
    } else {
        m_doc->setCurrentSubLayer(r.uid);
    }
    update();
}

QRect SubLayersList::lockRect(int row) const
{
    return QRect(width() - kPad + 2 - kButton, row * kRowHeight + (kRowHeight - kButton) / 2,
        kButton, kButton);
}

QRect SubLayersList::visibleRect(int row) const
{
    return lockRect(row).translated(-kButton, 0);
}

QRect SubLayersList::modeRect(int row) const
{
    return visibleRect(row).translated(-kButton - 2, 0);
}

SubLayersList::Hit SubLayersList::hitTest(const QPoint &pos, int *row) const
{
    const int r = pos.y() / kRowHeight;
    if (pos.y() < 0 || r >= rowCount())
        return Hit::None;
    if (row)
        *row = r;
    const Row &rr = m_rows[size_t(r)];
    if (modeRect(r).contains(pos))
        return Hit::Mode;
    if (!rr.isArt) {
        if (visibleRect(r).contains(pos))
            return Hit::Visible;
        if (lockRect(r).contains(pos))
            return Hit::Lock;
    }
    return Hit::Row;
}

void SubLayersList::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    const ThemeColors &c = Theme::colors();
    const Layer *layer = m_doc ? m_doc->currentLayer() : nullptr;
    p.fillRect(rect(), c.panel);
    if (!layer || !layer->isDrawingLayer()) {
        p.setPen(c.textDim);
        p.drawText(rect().adjusted(kPad, 0, -kPad, 0), Qt::AlignCenter | Qt::TextWordWrap,
            tr("Select a drawing layer to edit its sub-layers"));
        return;
    }
    p.setRenderHint(QPainter::Antialiasing, true);
    const int current = currentRow();
    const QFontMetrics fm(font());
    for (int i = 0; i < rowCount(); ++i) {
        const Row &r = m_rows[size_t(i)];
        const SubLayerDef *def = r.isArt ? nullptr : layer->subLayer(r.uid);
        if (!r.isArt && !def)
            continue;
        const QRect row(0, i * kRowHeight, width(), kRowHeight);
        const bool isCurrent = i == current;
        if (isCurrent) {
            QColor bg = c.accent;
            bg.setAlpha(60);
            p.fillRect(row.adjusted(2, 1, -2, -1), bg);
            p.fillRect(QRect(2, row.top() + 3, 2, kRowHeight - 6), c.accent);
        } else if (i == m_hover) {
            p.fillRect(row.adjusted(2, 1, -2, -1), c.panelAlt);
        }
        const bool dimmed = def && (!def->visible || layer->isEffectivelyLocked());
        const int indent = r.isArt ? 0 : 12;
        const QRect iconRect(kPad + indent + 2, row.top() + (kRowHeight - kIcon) / 2, kIcon, kIcon);
        const QColor textColor = isCurrent ? c.text : (dimmed ? c.textDim : c.text);

        if (r.isArt) {
            // Letter chip for the fixed art layers.
            p.setPen(Qt::NoPen);
            p.setBrush(isCurrent ? c.accent : c.panelAlt);
            p.drawRoundedRect(iconRect, 4, 4);
            QFont f = font();
            f.setPixelSize(10);
            f.setBold(true);
            p.setFont(f);
            p.setPen(isCurrent ? c.accentText : c.textDim);
            p.drawText(iconRect, Qt::AlignCenter, artLayerShortName(r.art));
            p.setFont(font());
        } else {
            icon(roleIconName(def->role))
                .paint(&p, iconRect, Qt::AlignCenter, def->visible ? QIcon::Normal : QIcon::Disabled,
                    isCurrent ? QIcon::On : QIcon::Off);
        }

        const int textLeft = iconRect.right() + 8;
        const int textRight = modeRect(i).left() - 6;
        QString text = r.isArt ? artLayerName(r.art) : def->name;
        if (!r.isArt && def->opacity < 0.999)
            text += QStringLiteral("  %1%").arg(int(std::lround(def->opacity * 100)));
        p.setPen(textColor);
        p.drawText(QRect(textLeft, row.top(), std::max(0, textRight - textLeft), kRowHeight),
            Qt::AlignVCenter | Qt::AlignLeft,
            fm.elidedText(text, Qt::ElideRight, std::max(0, textRight - textLeft)));

        // Mode (click toggles vector / bitmap).
        const ArtMode mode = r.isArt ? layer->artMode[size_t(r.art)] : def->mode;
        icon(modeIconName(mode))
            .paint(&p, modeRect(i).adjusted(3, 3, -3, -3), Qt::AlignCenter, QIcon::Disabled);
        if (!r.isArt) {
            icon(def->visible ? QStringLiteral("actions/eye") : QStringLiteral("actions/eye-off"))
                .paint(&p, visibleRect(i).adjusted(3, 3, -3, -3), Qt::AlignCenter,
                    def->visible ? QIcon::Normal : QIcon::Disabled);
            icon(def->locked ? QStringLiteral("actions/lock") : QStringLiteral("actions/unlock"))
                .paint(&p, lockRect(i).adjusted(3, 3, -3, -3), Qt::AlignCenter,
                    def->locked ? QIcon::Normal : QIcon::Disabled);
        }
    }
}

void SubLayersList::mousePressEvent(QMouseEvent *e)
{
    if (e->button() != Qt::LeftButton || !m_doc) {
        QWidget::mousePressEvent(e);
        return;
    }
    setFocus();
    endRename(true);
    int row = -1;
    const Hit hit = hitTest(e->position().toPoint(), &row);
    if (hit == Hit::None)
        return;
    const Row r = m_rows[size_t(row)];
    const Uid layerUid = m_doc->currentLayerUid();
    const Layer *layer = m_doc->currentLayer();
    switch (hit) {
    case Hit::Mode:
        if (r.isArt)
            setArtMode(r.art, layer->artMode[size_t(r.art)] == ArtMode::Vector ? ArtMode::Bitmap
                                                                              : ArtMode::Vector);
        else if (const SubLayerDef *d = layer->subLayer(r.uid))
            setSubLayerMode(r.uid, d->mode == ArtMode::Vector ? ArtMode::Bitmap : ArtMode::Vector);
        break;
    case Hit::Visible:
        m_doc->modifySubLayer(layerUid, r.uid, tr("Toggle Sub-Layer Visibility"),
            [](SubLayerDef &d) { d.visible = !d.visible; });
        break;
    case Hit::Lock:
        m_doc->modifySubLayer(layerUid, r.uid, tr("Toggle Sub-Layer Lock"),
            [](SubLayerDef &d) { d.locked = !d.locked; });
        break;
    default:
        activateRow(row);
        break;
    }
}

void SubLayersList::mouseDoubleClickEvent(QMouseEvent *e)
{
    int row = -1;
    if (hitTest(e->position().toPoint(), &row) == Hit::Row) {
        const Row r = m_rows[size_t(row)];
        if (!r.isArt) {
            renameSubLayer(r.uid);
            return;
        }
    }
    QWidget::mouseDoubleClickEvent(e);
}

void SubLayersList::mouseMoveEvent(QMouseEvent *e)
{
    const int row = e->position().toPoint().y() / kRowHeight;
    const int h = row >= 0 && row < rowCount() ? row : -1;
    if (h != m_hover) {
        m_hover = h;
        update();
    }
}

void SubLayersList::leaveEvent(QEvent *)
{
    m_hover = -1;
    update();
}

bool SubLayersList::event(QEvent *e)
{
    if (e->type() == QEvent::ShortcutOverride) {
        const auto *ke = static_cast<QKeyEvent *>(e);
        const int k = ke->key();
        if (isPlainKey(ke) && (k == Qt::Key_Delete || k == Qt::Key_F2)) {
            e->accept();
            return true;
        }
    }
    return QWidget::event(e);
}

void SubLayersList::keyPressEvent(QKeyEvent *e)
{
    const int cur = currentRow();
    if (e->key() == Qt::Key_Delete && cur >= 0 && !m_rows[size_t(cur)].isArt)
        removeSubLayer(m_rows[size_t(cur)].uid);
    else if (e->key() == Qt::Key_F2 && cur >= 0 && !m_rows[size_t(cur)].isArt)
        renameSubLayer(m_rows[size_t(cur)].uid);
    else if (e->key() == Qt::Key_Up && cur > 0)
        activateRow(cur - 1);
    else if (e->key() == Qt::Key_Down && cur >= 0 && cur + 1 < rowCount())
        activateRow(cur + 1);
    else
        QWidget::keyPressEvent(e);
}

void SubLayersList::contextMenuEvent(QContextMenuEvent *e)
{
    int row = -1;
    if (hitTest(e->pos(), &row) == Hit::None || !m_doc)
        return;
    activateRow(row);
    const Row r = m_rows[size_t(row)];
    const Layer *layer = m_doc->currentLayer();
    if (!layer)
        return;
    QMenu menu(this);
    auto modeMenu = [&](QMenu *parent, ArtMode current, std::function<void(ArtMode)> apply) {
        for (ArtMode m : { ArtMode::Vector, ArtMode::Bitmap }) {
            QAction *a = parent->addAction(icon(modeIconName(m)), modeName(m));
            a->setCheckable(true);
            a->setChecked(m == current);
            connect(a, &QAction::triggered, this, [apply, m]() { apply(m); });
        }
    };
    if (r.isArt) {
        QMenu *mm = menu.addMenu(icon(QStringLiteral("actions/bitmap")), tr("Mode"));
        modeMenu(mm, layer->artMode[size_t(r.art)], [this, r](ArtMode m) { setArtMode(r.art, m); });
    } else if (const SubLayerDef *d = layer->subLayer(r.uid)) {
        const Uid uid = r.uid;
        connect(menu.addAction(tr("Rename")), &QAction::triggered, this,
            [this, uid]() { renameSubLayer(uid); });
        QMenu *am = menu.addMenu(tr("Anchor"));
        for (ArtLayer a : kFrontToBack) {
            QAction *act = am->addAction(tr("In front of %1").arg(artLayerName(a)));
            act->setCheckable(true);
            act->setChecked(d->anchor == a);
            connect(act, &QAction::triggered, this, [this, uid, a]() { setSubLayerAnchor(uid, a); });
        }
        QMenu *mm = menu.addMenu(tr("Mode"));
        modeMenu(mm, d->mode, [this, uid](ArtMode m) { setSubLayerMode(uid, m); });
        menu.addSeparator();
        QAction *del = menu.addAction(icon(QStringLiteral("actions/delete")), tr("Delete"));
        connect(del, &QAction::triggered, this, [this, uid]() { removeSubLayer(uid); });
    }
    menu.exec(e->globalPos());
}

void SubLayersList::renameSubLayer(Uid uid)
{
    const Layer *layer = m_doc ? m_doc->currentLayer() : nullptr;
    const SubLayerDef *def = layer ? layer->subLayer(uid) : nullptr;
    if (!def)
        return;
    for (int i = 0; i < rowCount(); ++i) {
        if (!m_rows[size_t(i)].isArt && m_rows[size_t(i)].uid == uid) {
            m_renaming = uid;
            const int left = kPad + 12 + 2 + kIcon + 4;
            m_editor->setGeometry(
                QRect(left, i * kRowHeight + 2, std::max(40, modeRect(i).left() - left - 4),
                    kRowHeight - 4));
            m_editor->setText(def->name);
            m_editor->show();
            m_editor->setFocus();
            m_editor->selectAll();
            return;
        }
    }
}

bool SubLayersList::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_editor && m_renaming) {
        if (event->type() == QEvent::ShortcutOverride) {
            if (static_cast<QKeyEvent *>(event)->key() == Qt::Key_Escape) {
                event->accept(); // Keep a global Escape shortcut from stealing it
                return true;
            }
        } else if (event->type() == QEvent::KeyPress
            && static_cast<QKeyEvent *>(event)->key() == Qt::Key_Escape) {
            endRename(false); // Cancel: discard the typed name
            return true;
        }
    }
    return QWidget::eventFilter(watched, event);
}

void SubLayersList::endRename(bool accept)
{
    if (!m_renaming)
        return;
    // Only take the focus back if the editor still has it: when the rename ends because the
    // user clicked elsewhere (focus-out), that widget keeps the focus.
    const bool hadFocus = m_editor->hasFocus();
    const Uid uid = m_renaming;
    m_renaming = 0;
    const QString name = m_editor->text().trimmed();
    m_editor->hide();
    const Layer *layer = m_doc ? m_doc->currentLayer() : nullptr;
    const SubLayerDef *def = layer ? layer->subLayer(uid) : nullptr;
    if (accept && def && !name.isEmpty() && name != def->name)
        m_doc->modifySubLayer(layer->uid, uid, tr("Rename Sub-Layer"),
            [name](SubLayerDef &d) { d.name = name; });
    if (hadFocus)
        setFocus();
}

void SubLayersList::removeSubLayer(Uid uid)
{
    if (m_doc && m_doc->currentLayer())
        m_doc->removeSubLayer(m_doc->currentLayerUid(), uid);
}

void SubLayersList::setSubLayerAnchor(Uid uid, ArtLayer anchor)
{
    if (!m_doc || !m_doc->currentLayer())
        return;
    m_doc->modifySubLayer(m_doc->currentLayerUid(), uid, tr("Move Sub-Layer"),
        [anchor](SubLayerDef &d) { d.anchor = anchor; });
}

void SubLayersList::setSubLayerMode(Uid uid, ArtMode mode)
{
    if (!m_doc || !m_doc->currentLayer())
        return;
    m_doc->modifySubLayer(m_doc->currentLayerUid(), uid, tr("Set Sub-Layer Mode"),
        [mode](SubLayerDef &d) { d.mode = mode; });
}

void SubLayersList::setArtMode(ArtLayer art, ArtMode mode)
{
    Layer *l = m_doc ? m_doc->currentLayer() : nullptr;
    if (!l || !l->isDrawingLayer() || l->artMode[size_t(art)] == mode)
        return;
    m_doc->modifyLayer(l->uid, tr("Set %1 Art Mode").arg(artLayerName(art)),
        [art, mode](Layer &x) { x.artMode[size_t(art)] = mode; });
}

// ---------------------------------------------------------------------------------------
// SubLayersSection

SubLayersSection::SubLayersSection(Document *doc, QWidget *parent)
    : QWidget(parent)
    , m_doc(doc)
{
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    auto *header = new QWidget(this);
    auto *hl = new QHBoxLayout(header);
    hl->setContentsMargins(4, 0, 4, 0);
    hl->setSpacing(4);
    m_toggle = new QToolButton(header);
    m_toggle->setAutoRaise(true);
    m_toggle->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_toggle->setIconSize(QSize(16, 16));
    m_toggle->setFocusPolicy(Qt::NoFocus);
    m_toggle->setText(tr("CEL SUB-LAYERS"));
    m_toggle->setMinimumHeight(26);
    QFont f = m_toggle->font();
    f.setPixelSize(10);
    f.setBold(true);
    f.setLetterSpacing(QFont::AbsoluteSpacing, 0.8);
    m_toggle->setFont(f);
    connect(m_toggle, &QToolButton::clicked, this, [this]() { setExpanded(!showsList()); });
    hl->addWidget(m_toggle);
    hl->addStretch(1);

    m_add = flatButton(header, QStringLiteral("actions/add"), tr("Add sub-layer"));
    m_add->setPopupMode(QToolButton::InstantPopup);
    auto *menu = new QMenu(m_add);
    const auto &presets = subLayerPresets();
    for (size_t i = 0; i < presets.size(); ++i) {
        const SubLayerPreset &p = presets[i];
        QAction *a = menu->addAction(
            icon(roleIconName(p.role)), QCoreApplication::translate("wp::SubLayers", p.name));
        connect(a, &QAction::triggered, this, [this, i]() {
            if (m_doc && m_doc->currentLayer())
                addSubLayerPreset(m_doc, m_doc->currentLayerUid(), int(i));
        });
    }
    m_add->setMenu(menu);
    hl->addWidget(m_add);
    root->addWidget(header);

    m_body = new QWidget(this);
    auto *bl = new QVBoxLayout(m_body);
    bl->setContentsMargins(0, 0, 0, 4);
    bl->setSpacing(4);
    m_list = new SubLayersList(doc, m_body);
    bl->addWidget(m_list);

    m_opacityRow = new QWidget(m_body);
    auto *ol = new QHBoxLayout(m_opacityRow);
    ol->setContentsMargins(8, 0, 8, 0);
    ol->setSpacing(8);
    auto *lbl = new QLabel(tr("Opacity"), m_opacityRow);
    lbl->setProperty("dim", true);
    ol->addWidget(lbl);
    m_opacity = new SliderSpin(0, 100, 100, 0, m_opacityRow);
    m_opacity->setSuffix(QStringLiteral(" %"));
    ol->addWidget(m_opacity, 1);
    connect(m_opacity, &SliderSpin::valueChanged, this, [this](double v) {
        if (m_updating || !m_doc)
            return;
        const Uid sub = m_doc->currentSubLayer();
        if (!sub || !m_doc->currentLayer())
            return;
        m_doc->modifySubLayer(
            m_doc->currentLayerUid(), sub, tr("Sub-Layer Opacity"),
            [v](SubLayerDef &d) { d.opacity = v / 100.0; }, QStringLiteral("sublayer-opacity-%1-").arg(sub));
    });
    bl->addWidget(m_opacityRow);
    root->addWidget(m_body);

    // No taller than it needs: the rest belongs to the layers.
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);
    connect(m_list, &SubLayersList::currentTargetChanged, this, &SubLayersSection::syncOpacity);
    if (m_doc)
        connect(m_doc, &Document::layerChanged, this, [this](Uid) { syncOpacity(); });
    connect(ThemeNotifier::instance(), &ThemeNotifier::themeChanged, this,
        &SubLayersSection::refreshIcons);
    refreshIcons();
    syncOpacity();
}

void SubLayersSection::refreshIcons()
{
    m_toggle->setIcon(icon(showsList() ? QStringLiteral("actions/expand")
                                      : QStringLiteral("actions/collapse")));
    m_add->setIcon(icon(QStringLiteral("actions/add")));
}

void SubLayersSection::setExpanded(bool expanded)
{
    m_expanded = expanded;
    if (expanded)
        m_squeezed = false; // Asked for by hand
    apply();
}

void SubLayersSection::setSqueezed(bool squeezed)
{
    // Only a change of the room counts, so that a list opened by hand stays.
    if (squeezed == m_tight)
        return;
    m_tight = m_squeezed = squeezed;
    apply();
}

void SubLayersSection::apply()
{
    m_body->setVisible(showsList());
    refreshIcons();
    updateGeometry();
}

int SubLayersSection::openHeight() const
{
    // The header, the list and its space below.
    return m_toggle->sizeHint().height() + m_list->sizeHint().height() + 8;
}

void SubLayersSection::syncOpacity()
{
    const Layer *l = m_doc ? m_doc->currentLayer() : nullptr;
    const SubLayerDef *def = l && m_doc->currentSubLayer() ? l->subLayer(m_doc->currentSubLayer())
                                                            : nullptr;
    m_opacityRow->setVisible(def != nullptr);
    if (def) {
        m_updating = true;
        m_opacity->setValue(def->opacity * 100.0);
        m_updating = false;
    }
}

} // namespace wp
