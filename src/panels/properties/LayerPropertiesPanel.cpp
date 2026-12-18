#include "panels/layers/BlendPreview.h"
#include "panels/layers/TagColours.h"
#include "panels/properties/LayerPropertiesPanel.h"

#include "app/Theme.h"
#include "panels/effects/ParamEditors.h"
#include "panels/properties/PropertyWidgets.h"
#include "widgets/OptionsForm.h"

#include <QAction>
#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPainter>
#include <QPixmap>
#include <QScrollArea>
#include <QSpinBox>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace wp {

namespace {

    struct ChannelRow {
        Channel channel;
        const char *label;
        double min, max;
        int decimals;
        const char *suffix;
        double displayScale; // Stored value * displayScale = shown value
    };

    const ChannelRow kRows[] = {
        { Channel::PosX, QT_TRANSLATE_NOOP("wp::LayerPropertiesPanel", "Position X"), -1e6, 1e6, 2,
            " px", 1 },
        { Channel::PosY, QT_TRANSLATE_NOOP("wp::LayerPropertiesPanel", "Position Y"), -1e6, 1e6, 2,
            " px", 1 },
        { Channel::PosZ, QT_TRANSLATE_NOOP("wp::LayerPropertiesPanel", "Position Z"), -1e6, 1e6, 2,
            "", 1 },
        { Channel::Rotation, QT_TRANSLATE_NOOP("wp::LayerPropertiesPanel", "Rotation"), -36000,
            36000, 2, "°", 1 },
        { Channel::ScaleX, QT_TRANSLATE_NOOP("wp::LayerPropertiesPanel", "Scale X"), -100000,
            100000, 1, " %", 100 },
        { Channel::ScaleY, QT_TRANSLATE_NOOP("wp::LayerPropertiesPanel", "Scale Y"), -100000,
            100000, 1, " %", 100 },
        { Channel::Skew, QT_TRANSLATE_NOOP("wp::LayerPropertiesPanel", "Skew"), -89, 89, 2, "°",
            1 },
        { Channel::PivotX, QT_TRANSLATE_NOOP("wp::LayerPropertiesPanel", "Pivot X"), -1e6, 1e6, 2,
            " px", 1 },
        { Channel::PivotY, QT_TRANSLATE_NOOP("wp::LayerPropertiesPanel", "Pivot Y"), -1e6, 1e6, 2,
            " px", 1 },
    };

    QToolButton *miniButton(
        QWidget *parent, const QString &iconName, const QString &fallback, const QString &tip)
    {
        auto *b = new QToolButton(parent);
        b->setAutoRaise(true);
        b->setFixedSize(22, 22);
        b->setToolTip(tip);
        const QIcon ic = iconName.isEmpty() ? QIcon() : icon(iconName);
        if (ic.isNull())
            b->setText(fallback);
        else
            b->setIcon(ic);
        return b;
    }

    QPixmap swatch(const QColor &c)
    {
        QPixmap pm(14, 14);
        pm.fill(Qt::transparent);
        if (c.isValid()) {
            QPainter p(&pm);
            p.setRenderHint(QPainter::Antialiasing);
            p.setBrush(c);
            p.setPen(QPen(Theme::colors().border, 1));
            p.drawEllipse(QRectF(1.5, 1.5, 11, 11));
        }
        return pm;
    }

    QVector<TagColour> tagColors()
    {
        QVector<TagColour> v;
        v.push_back({ QT_TRANSLATE_NOOP("wp::LayerPropertiesPanel", "None"), QColor() });
        for (const TagColour &t : layerTagColours())
            v.push_back(t);
        return v;
    }

    void clearLayout(QLayout *l)
    {
        while (QLayoutItem *item = l->takeAt(0)) {
            if (QWidget *w = item->widget()) {
                w->hide();
                w->deleteLater();
            }
            delete item;
        }
    }

} // namespace

LayerPropertiesPanel::LayerPropertiesPanel(const AppContext &ctx, QWidget *parent)
    : QWidget(parent)
    , m_doc(ctx.doc)
{
    build();
    new BlendPreview(m_blend, ctx.canvas);
    if (m_doc) {
        connect(m_doc, &Document::currentLayerChanged, this, [this]() { refresh(); });
        connect(m_doc, &Document::layersChanged, this, [this]() { refresh(); });
        connect(m_doc, &Document::documentReset, this, [this]() { refresh(); });
        connect(m_doc, &Document::layerChanged, this, [this](Uid uid) {
            if (uid == m_uid)
                refresh();
        });
        connect(m_doc, &Document::currentFrameChanged, this, [this]() { refreshValues(); });
        connect(m_doc, &Document::currentArtLayerChanged, this, [this]() { rebuildArt(); });
        connect(m_doc, &Document::currentSubLayerChanged, this, [this]() { rebuildArt(); });
    }
    // Icons and tag colours come from the theme: rebuild the generated rows.
    connect(ThemeNotifier::instance(), &ThemeNotifier::themeChanged, this, [this]() {
        rebuildArt();
        rebuildEffects();
    });
    refresh();
}

Layer *LayerPropertiesPanel::layer() const
{
    if (!m_doc)
        return nullptr;
    Layer *l = m_doc->currentLayer();
    return (l && l != m_doc->rootLayer()) ? l : nullptr;
}

void LayerPropertiesPanel::build()
{
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    auto *empty = new QLabel(tr("No layer selected."), this);
    empty->setProperty("dim", true);
    empty->setAlignment(Qt::AlignHCenter | Qt::AlignTop);
    empty->setContentsMargins(10, 16, 10, 10);
    m_emptyLabel = empty;
    root->addWidget(empty);

    auto *scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_content = scroll;
    root->addWidget(scroll, 1);

    auto *inner = new QWidget;
    auto *v = new QVBoxLayout(inner);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);
    scroll->setWidget(inner);

    // --- Layer ---------------------------------------------------------------
    auto *form = new OptionsForm(inner);
    form->addSection(tr("Layer"));
    m_name = new QLineEdit;
    connect(m_name, &QLineEdit::editingFinished, this, [this]() {
        if (!m_updating)
            setLayerName(m_name->text());
    });
    form->addWidget(tr("Name"), m_name);
    m_type = new QLabel;
    m_type->setProperty("dim", true);
    form->addWidget(tr("Type"), m_type);

    auto *flags = new QWidget;
    auto *fh = new QHBoxLayout(flags);
    fh->setContentsMargins(0, 0, 0, 0);
    m_visible = new QCheckBox(tr("Visible"));
    m_locked = new QCheckBox(tr("Locked"));
    fh->addWidget(m_visible);
    fh->addWidget(m_locked);
    fh->addStretch(1);
    connect(m_visible, &QCheckBox::toggled, this, [this](bool on) {
        if (!m_updating)
            setLayerVisible(on);
    });
    connect(m_locked, &QCheckBox::toggled, this, [this](bool on) {
        if (!m_updating)
            setLayerLocked(on);
    });
    form->addFullWidthWidget(flags);

    m_tag = new QComboBox;
    for (const TagColour &t : tagColors()) {
        const bool none = !t.colour.isValid();
        m_tag->addItem(QIcon(swatch(t.colour)),
            QCoreApplication::translate(none ? "wp::LayerPropertiesPanel" : "wp::LayerTags", t.name),
            t.colour);
    }
    connect(m_tag, &QComboBox::activated, this, [this](int i) {
        if (!m_updating)
            setTagColor(m_tag->itemData(i).value<QColor>());
    });
    form->addWidget(tr("Colour tag"), m_tag);

    m_blend = new QComboBox;
    m_blend->addItems(blendModeNames());
    connect(m_blend, &QComboBox::activated, this, [this](int i) {
        if (!m_updating)
            setBlendMode(i);
    });
    form->addWidget(tr("Blend mode"), m_blend);

    auto *opRow = new QWidget;
    auto *oh = new QHBoxLayout(opRow);
    oh->setContentsMargins(0, 0, 0, 0);
    oh->setSpacing(4);
    m_opacity = new SliderSpin(0, 100, 100, 0, opRow);
    m_opacity->setSuffix(QStringLiteral(" %"));
    connect(m_opacity, &SliderSpin::valueChanged, this, [this](double v) {
        if (!m_updating)
            setOpacity(v);
    });
    oh->addWidget(m_opacity, 1);
    m_opacityKey = miniButton(opRow, QStringLiteral("actions/keyframe"), QStringLiteral("◆"),
        tr("Add or remove an opacity keyframe"));
    m_opacityKey->setCheckable(true);
    connect(m_opacityKey, &QToolButton::clicked, this, [this]() {
        const bool was = !m_opacityKey->isChecked();
        QSignalBlocker b(m_opacityKey);
        m_opacityKey->setChecked(was);
        toggleKey(Channel::Opacity);
    });
    oh->addWidget(m_opacityKey);
    form->addWidget(tr("Opacity"), opRow);
    v->addWidget(form);

    // --- Transform -----------------------------------------------------------
    auto *tform = new OptionsForm(inner);
    tform->addSection(tr("Transform"));
    for (const ChannelRow &r : kRows) {
        auto *s = new KeyedSpin(r.min, r.max, r.decimals, QString::fromUtf8(r.suffix), tform);
        m_spins[int(r.channel)] = s;
        const Channel ch = r.channel;
        const double scale = r.displayScale;
        connect(s, &KeyedSpin::valueEdited, this, [this, ch, scale](double shown) {
            if (!m_updating)
                setTransformValue(ch, shown / scale);
        });
        connect(s, &KeyedSpin::keyToggled, this, [this, ch]() { toggleKey(ch); });
        tform->addWidget(QCoreApplication::translate("wp::LayerPropertiesPanel", r.label), s);
        if (ch == Channel::ScaleY) {
            tform->addCheck(
                tr("Lock scale aspect"), m_lockAspect, [this](bool on) { m_lockAspect = on; });
        }
    }
    m_step = new QSpinBox(tform);
    m_step->setRange(1, 24);
    m_step->setSuffix(tr(" frame(s)"));
    m_step->setToolTip(tr("Stepped keys: hold each animated value for N frames "
                          "(1 = smooth, 2 = on 2s, 3 = on 3s)"));
    connect(m_step, &QSpinBox::valueChanged, this, [this](int n) {
        if (!m_updating)
            setKeyStep(n);
    });
    tform->addWidget(tr("Key step"), m_step);
    v->addWidget(tform);

    // --- Art layers ----------------------------------------------------------
    m_artHost = new QWidget(inner);
    m_artLayout = new QVBoxLayout(m_artHost);
    m_artLayout->setContentsMargins(0, 0, 0, 0);
    m_artLayout->setSpacing(0);
    v->addWidget(m_artHost);

    // --- Effects -------------------------------------------------------------
    m_effectsHost = new QWidget(inner);
    m_effectsLayout = new QVBoxLayout(m_effectsHost);
    m_effectsLayout->setContentsMargins(0, 0, 0, 0);
    m_effectsLayout->setSpacing(0);
    v->addWidget(m_effectsHost);
    v->addStretch(1);
}

void LayerPropertiesPanel::setEmpty(bool empty)
{
    m_emptyLabel->setVisible(empty);
    m_content->setVisible(!empty);
}

void LayerPropertiesPanel::refresh()
{
    Layer *l = layer();
    const Uid newUid = l ? l->uid : 0;
    const bool switched = newUid != m_uid;
    m_uid = newUid;
    setEmpty(!l);
    if (!l) {
        rebuildArt();
        rebuildEffects();
        return;
    }
    m_updating = true;
    if (m_name->text() != l->name)
        m_name->setText(l->name);
    {
        QString typeName;
        switch (l->type) {
        case LayerType::Drawing:
            typeName = tr("Drawing");
            break;
        case LayerType::Peg:
            typeName = tr("Peg");
            break;
        case LayerType::Group:
            typeName = tr("Group");
            break;
        case LayerType::Adjustment:
            typeName = tr("Adjustment");
            break;
        case LayerType::Generator:
            typeName = tr("Generator");
            break;
        }
        m_type->setText(typeName);
    }
    {
        QSignalBlocker b1(m_visible), b2(m_locked), b3(m_tag), b4(m_blend);
        m_visible->setChecked(l->visible);
        m_locked->setChecked(l->locked);
        int tagIndex = 0;
        for (int i = 0; i < m_tag->count(); ++i)
            if (m_tag->itemData(i).value<QColor>() == l->tagColor
                || (!l->tagColor.isValid() && !m_tag->itemData(i).value<QColor>().isValid()))
                tagIndex = i;
        m_tag->setCurrentIndex(tagIndex);
        if (l->isContainer() && m_blend->count() == int(BlendMode::PassThrough))
            m_blend->addItem(blendModeName(BlendMode::PassThrough));
        else if (!l->isContainer() && m_blend->count() > int(BlendMode::PassThrough))
            m_blend->removeItem(int(BlendMode::PassThrough));
        m_blend->setCurrentIndex(int(l->blend));
    }
    m_updating = false;
    refreshValues();
    rebuildArt();
    if (switched || !m_selfEdit)
        rebuildEffects();
}

void LayerPropertiesPanel::setKeyStep(int step)
{
    if (m_uid && layer() && layer()->transform.step() != step)
        m_doc->modifyTransform(
            m_uid, tr("Set Key Step"), [step](LayerTransform &t) { t.setStep(step); },
            QStringLiteral("key-step"));
}

void LayerPropertiesPanel::refreshValues()
{
    Layer *l = layer();
    if (!l)
        return;
    const int f = m_doc->currentFrame();
    m_updating = true;
    for (const ChannelRow &r : kRows) {
        const AnimatedValue &a = l->transform.channel(r.channel);
        m_spins[int(r.channel)]->setDisplay(
            a.valueAt(f) * r.displayScale, a.hasKey(f), a.isAnimated());
    }
    m_step->setValue(l->transform.step());
    const AnimatedValue &op = l->transform.channel(Channel::Opacity);
    m_opacity->setValue(op.valueAt(f));
    {
        QSignalBlocker b(m_opacityKey);
        m_opacityKey->setChecked(op.hasKey(f));
    }
    m_updating = false;
}

void LayerPropertiesPanel::editLayer(
    const QString &text, const std::function<void(Layer &)> &fn, const QString &mergeKey)
{
    if (!m_doc || !m_uid)
        return;
    const bool was = m_selfEdit;
    m_selfEdit = true;
    m_doc->modifyLayer(m_uid, text, fn, mergeKey);
    m_selfEdit = was;
}

// --- Layer settings -----------------------------------------------------------

void LayerPropertiesPanel::setLayerName(const QString &name)
{
    Layer *l = layer();
    if (!l || name.isEmpty() || name == l->name)
        return;
    editLayer(tr("Rename Layer"), [name](Layer &x) { x.name = name; });
}

void LayerPropertiesPanel::setLayerVisible(bool visible)
{
    Layer *l = layer();
    if (!l || l->visible == visible)
        return;
    editLayer(visible ? tr("Show Layer") : tr("Hide Layer"),
        [visible](Layer &x) { x.visible = visible; });
}

void LayerPropertiesPanel::setLayerLocked(bool locked)
{
    Layer *l = layer();
    if (!l || l->locked == locked)
        return;
    editLayer(
        locked ? tr("Lock Layer") : tr("Unlock Layer"), [locked](Layer &x) { x.locked = locked; });
}

void LayerPropertiesPanel::setTagColor(const QColor &color)
{
    Layer *l = layer();
    if (!l || l->tagColor == color)
        return;
    editLayer(tr("Set Layer Colour Tag"), [color](Layer &x) { x.tagColor = color; });
}

void LayerPropertiesPanel::setBlendMode(int index)
{
    Layer *l = layer();
    if (!l || index < 0 || index >= blendModeNames().size() || int(l->blend) == index
        || (index == int(BlendMode::PassThrough) && !l->isContainer()))
        return;
    editLayer(tr("Set Blend Mode"), [index](Layer &x) { x.blend = BlendMode(index); });
}

void LayerPropertiesPanel::setOpacity(double percent)
{
    if (!layer())
        return;
    m_selfEdit = true;
    m_doc->setChannelValue(m_uid, Channel::Opacity, m_doc->currentFrame(),
        std::clamp(percent, 0.0, 100.0),
        QStringLiteral("prop-opacity-%1").arg(m_doc->currentFrame())); // Per frame: no merging across frames
    m_selfEdit = false;
}

void LayerPropertiesPanel::setTransformValue(Channel channel, double value)
{
    Layer *l = layer();
    if (!l)
        return;
    const int f = m_doc->currentFrame();
    const QString key = QStringLiteral("prop-%1-%2").arg(int(channel)).arg(f);
    m_selfEdit = true;
    if (m_lockAspect && (channel == Channel::ScaleX || channel == Channel::ScaleY)) {
        const Channel other = channel == Channel::ScaleX ? Channel::ScaleY : Channel::ScaleX;
        const double cur = l->transform.channel(channel).valueAt(f);
        const double oth = l->transform.channel(other).valueAt(f);
        const double newOther = std::abs(cur) > 1e-9 ? oth * value / cur : value;
        const bool animate = m_doc->viewOptions().animateMode;
        m_doc->modifyTransform(
            m_uid, tr("Change Scale"),
            [&](LayerTransform &t) {
                AnimatedValue &a = t.channel(channel);
                a.setValue(f, value, animate || a.isAnimated());
                AnimatedValue &b = t.channel(other);
                b.setValue(f, newOther, animate || b.isAnimated());
            },
            key);
    } else {
        m_doc->setChannelValue(m_uid, channel, f, value, key);
    }
    m_selfEdit = false;
}

void LayerPropertiesPanel::toggleKey(Channel channel)
{
    Layer *l = layer();
    if (!l)
        return;
    const int f = m_doc->currentFrame();
    const bool has = l->transform.channel(channel).hasKey(f);
    m_selfEdit = true;
    m_doc->modifyTransform(
        m_uid, has ? tr("Delete Keyframe") : tr("Insert Keyframe"), [&](LayerTransform &t) {
            AnimatedValue &a = t.channel(channel);
            if (has)
                a.removeKey(f);
            else
                a.setKey(f, a.valueAt(f));
        });
    m_selfEdit = false;
    refreshValues(); // Restores the toggle when the edit did nothing
}

void LayerPropertiesPanel::setAspectLocked(bool locked)
{
    m_lockAspect = locked;
}

// --- Art layers ---------------------------------------------------------------

void LayerPropertiesPanel::setArtMode(ArtLayer art, ArtMode mode)
{
    Layer *l = layer();
    if (!l || !l->isDrawingLayer() || l->artMode[size_t(art)] == mode)
        return;
    editLayer(tr("Set %1 Art Mode").arg(artLayerName(art)),
        [art, mode](Layer &x) { x.artMode[size_t(art)] = mode; });
}

void LayerPropertiesPanel::makeCurrentArtLayer(ArtLayer art)
{
    if (m_doc)
        m_doc->setCurrentArtLayer(art);
}

void LayerPropertiesPanel::rebuildArt()
{
    clearLayout(m_artLayout);
    Layer *l = layer();
    m_artHost->setVisible(l && l->isDrawingLayer());
    if (!l || !l->isDrawingLayer())
        return;
    auto *form = new OptionsForm(m_artHost);
    form->addSection(tr("Art Layers"));
    const ArtLayer order[]
        = { ArtLayer::Overlay, ArtLayer::Line, ArtLayer::Colour, ArtLayer::Underlay };
    for (ArtLayer art : order) {
        auto *row = new QWidget;
        auto *h = new QHBoxLayout(row);
        h->setContentsMargins(0, 0, 0, 0);
        h->setSpacing(2);
        auto *group = new QButtonGroup(row);
        group->setExclusive(true);
        const ArtMode mode = l->artMode[size_t(art)];
        const QString names[] = { tr("Vector"), tr("Bitmap") };
        const QString icons[]
            = { QStringLiteral("actions/vector"), QStringLiteral("actions/bitmap") };
        for (int i = 0; i < 2; ++i) {
            auto *b = new QToolButton(row);
            b->setCheckable(true);
            b->setText(names[i]);
            b->setAutoRaise(false);
            b->setStyleSheet(
                QStringLiteral("QToolButton { border: 1px solid %1; border-radius: 4px; "
                               "padding: 3px 6px; } QToolButton:checked { border-color: %2; }")
                    .arg(Theme::colors().border.name(), Theme::colors().accent.name()));
            b->setToolTip(tr("%1 art on the %2 layer").arg(names[i], artLayerName(art)));
            b->setChecked(int(mode) == i);
            b->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
            Q_UNUSED(icons);
            group->addButton(b, i);
            h->addWidget(b, 1);
        }
        connect(group, &QButtonGroup::idClicked, this,
            [this, art](int id) { setArtMode(art, ArtMode(id)); });
        auto *cur = miniButton(row, {}, QStringLiteral("●"),
            tr("Make %1 the current art layer").arg(artLayerName(art)));
        cur->setCheckable(true);
        cur->setChecked(m_doc && !m_doc->currentSubLayer() && m_doc->currentArtLayer() == art);
        connect(cur, &QToolButton::clicked, this, [this, art]() { makeCurrentArtLayer(art); });
        h->addWidget(cur);
        form->addWidget(artLayerName(art), row);
    }
    m_artLayout->addWidget(form);
}

// --- Effects ------------------------------------------------------------------

void LayerPropertiesPanel::addEffect(LayerEffect::Type type)
{
    Layer *l = layer();
    if (!l)
        return;
    if (l->isEffectivelyLocked())
        return; // Locked layers keep their effects
    editLayer(tr("Add %1 Effect").arg(LayerEffect::typeName(type)),
        [type](Layer &x) { x.effects.push_back(LayerEffect::create(type)); });
    rebuildEffects();
}

void LayerPropertiesPanel::removeEffect(int index)
{
    Layer *l = layer();
    if (!l || index < 0 || index >= l->effects.size())
        return;
    if (l->isEffectivelyLocked())
        return; // Locked layers keep their effects
    editLayer(tr("Remove Effect"), [index](Layer &x) { x.effects.removeAt(index); });
    rebuildEffects();
}

void LayerPropertiesPanel::moveEffect(int index, int delta)
{
    Layer *l = layer();
    const int to = index + delta;
    if (!l || index < 0 || index >= l->effects.size() || to < 0 || to >= l->effects.size())
        return;
    if (l->isEffectivelyLocked())
        return; // Locked layers keep their effects
    editLayer(tr("Reorder Effects"), [index, to](Layer &x) { x.effects.swapItemsAt(index, to); });
    rebuildEffects();
}

void LayerPropertiesPanel::setEffectEnabled(int index, bool enabled)
{
    Layer *l = layer();
    if (!l || index < 0 || index >= l->effects.size() || l->effects[index].enabled == enabled)
        return;
    if (l->isEffectivelyLocked())
        return; // Locked layers keep their effects
    editLayer(enabled ? tr("Enable Effect") : tr("Disable Effect"),
        [index, enabled](Layer &x) { x.effects[index].enabled = enabled; });
}

void LayerPropertiesPanel::setEffectParam(int index, const QString &key, const QVariant &value)
{
    Layer *l = layer();
    if (!l || index < 0 || index >= l->effects.size())
        return;
    if (l->isEffectivelyLocked())
        return; // Locked layers keep their effects
    editLayer(
        tr("Edit Effect"), [index, key, value](Layer &x) { x.effects[index].params[key] = value; },
        QStringLiteral("fx-%1-%2").arg(index).arg(key));
}

void LayerPropertiesPanel::addParamEditors(OptionsForm *form, int index, const LayerEffect &fx)
{
    addEffectParamEditors(form, LayerEffect::paramSpecs(fx.type), fx.params, m_doc.data(),
        [this, index](const QString &key, const QVariant &v) { setEffectParam(index, key, v); });
}

void LayerPropertiesPanel::rebuildEffects()
{
    clearLayout(m_effectsLayout);
    Layer *l = layer();
    m_effectsHost->setVisible(l != nullptr);
    if (!l)
        return;

    auto *head = new OptionsForm(m_effectsHost);
    head->addSection(tr("Effects"));
    auto *add = new QToolButton;
    add->setText(tr("Add effect"));
    add->setIcon(icon(QStringLiteral("actions/add")));
    add->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    add->setPopupMode(QToolButton::InstantPopup);
    add->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    auto *menu = new QMenu(add);
    const QVector<LayerEffect::Type> types = LayerEffect::allTypes();
    for (LayerEffect::Type t : types) {
        QAction *a = menu->addAction(LayerEffect::typeName(t));
        connect(a, &QAction::triggered, this, [this, t]() { addEffect(t); });
    }
    add->setMenu(menu);
    head->addFullWidthWidget(add);
    m_effectsLayout->addWidget(head);

    if (l->effects.isEmpty()) {
        auto *note = new QLabel(tr("No effects."));
        note->setProperty("dim", true);
        note->setContentsMargins(10, 0, 10, 8);
        m_effectsLayout->addWidget(note);
        return;
    }

    const ThemeColors &c = Theme::colors();
    for (int i = 0; i < l->effects.size(); ++i) {
        const LayerEffect &fx = l->effects[i];
        auto *card = new QFrame;
        card->setObjectName(QStringLiteral("effectCard"));
        card->setStyleSheet(QStringLiteral(
            "#effectCard { background: %1; border: 1px solid %2; border-radius: 6px; }")
                                .arg(c.panelAlt.name(), c.border.name()));
        auto *cv = new QVBoxLayout(card);
        cv->setContentsMargins(8, 6, 8, 4);
        cv->setSpacing(2);
        auto *hr = new QHBoxLayout;
        hr->setSpacing(2);
        auto *en = new QCheckBox(LayerEffect::typeName(fx.type));
        en->setChecked(fx.enabled);
        connect(en, &QCheckBox::toggled, this, [this, i](bool on) { setEffectEnabled(i, on); });
        hr->addWidget(en, 1);
        auto *up = miniButton(card, {}, QStringLiteral("▲"), tr("Move effect up"));
        auto *down = miniButton(card, {}, QStringLiteral("▼"), tr("Move effect down"));
        auto *del = miniButton(
            card, QStringLiteral("actions/delete"), QStringLiteral("✕"), tr("Remove effect"));
        up->setEnabled(i > 0);
        down->setEnabled(i + 1 < l->effects.size());
        connect(up, &QToolButton::clicked, this, [this, i]() { moveEffect(i, -1); });
        connect(down, &QToolButton::clicked, this, [this, i]() { moveEffect(i, 1); });
        connect(del, &QToolButton::clicked, this, [this, i]() { removeEffect(i); });
        hr->addWidget(up);
        hr->addWidget(down);
        hr->addWidget(del);
        cv->addLayout(hr);
        auto *pf = new OptionsForm(card);
        pf->layout()->setContentsMargins(0, 2, 0, 2);
        addParamEditors(pf, i, fx);
        cv->addWidget(pf);
        auto *wrap = new QWidget;
        auto *wl = new QVBoxLayout(wrap);
        wl->setContentsMargins(10, 0, 10, 6);
        wl->addWidget(card);
        m_effectsLayout->addWidget(wrap);
    }
}

WP_REGISTER_PANEL({ "layerproperties", QT_TRANSLATE_NOOP("wp::Panels", "Layer Properties"),
    Qt::RightDockWidgetArea, true, 20, "right-top",
    [](const AppContext &ctx, QWidget *parent) -> QWidget * {
        return new LayerPropertiesPanel(ctx, parent);
    } })

} // namespace wp
