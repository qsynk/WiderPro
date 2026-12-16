#include "panels/effects/EffectsPanel.h"

#include "app/Theme.h"
#include "panels/effects/EffectPresets.h"
#include "widgets/OptionsForm.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDrag>
#include <QDragEnterEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QScrollArea>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>

namespace wp {

namespace {

    const char *kMime = "application/x-widerpro-effect-index";

    // Small drag handle on an effect card.
    class GripLabel : public QLabel {
        Q_OBJECT

    public:
        explicit GripLabel(QWidget *parent)
            : QLabel(parent)
        {
            setFixedSize(16, 22);
            setAlignment(Qt::AlignCenter);
            setCursor(Qt::OpenHandCursor);
            setToolTip(tr("Drag to reorder"));
            setPixmap(icon(QStringLiteral("effects/grip")).pixmap(14, 14));
        }

    signals:
        void dragStarted();

    protected:
        void mousePressEvent(QMouseEvent *e) override
        {
            if (e->button() == Qt::LeftButton)
                m_press = e->position().toPoint();
            m_armed = e->button() == Qt::LeftButton;
        }
        void mouseMoveEvent(QMouseEvent *e) override
        {
            if (m_armed && (e->position().toPoint() - m_press).manhattanLength() > 4) {
                m_armed = false;
                emit dragStarted();
            }
        }
        void mouseReleaseEvent(QMouseEvent *) override { m_armed = false; }

    private:
        QPoint m_press;
        bool m_armed = false;
    };

    QToolButton *iconButton(QWidget *parent, const QString &iconName, const QString &tip)
    {
        auto *b = new QToolButton(parent);
        b->setAutoRaise(true);
        b->setFixedSize(22, 22);
        b->setIconSize(QSize(16, 16));
        b->setToolTip(tip);
        b->setIcon(icon(iconName));
        return b;
    }

    // Builds editors for ParamSpecs; `set` receives (key, value).
    void addParamEditors(OptionsForm *form, const QVector<ParamSpec> &specs,
        const QVariantMap &values, const std::function<void(const QString &, const QVariant &)> &set)
    {
        for (const ParamSpec &spec : specs) {
            const QString key = spec.key;
            switch (spec.kind) {
            case ParamSpec::Kind::Number:
                form->addSlider(spec.label, spec.min, spec.max, values.value(key).toDouble(),
                    spec.decimals, [set, key](double v) { set(key, v); });
                break;
            case ParamSpec::Kind::Color:
                form->addColor(spec.label, values.value(key).value<QColor>(),
                    [set, key](const QColor &c) { set(key, c); });
                break;
            case ParamSpec::Kind::Bool:
                form->addCheck(spec.label, values.value(key).toBool(),
                    [set, key](bool v) { set(key, v); });
                break;
            case ParamSpec::Kind::Choice: {
                const QVariant cur = values.value(key);
                const bool asIndex = cur.typeId() != QMetaType::QString;
                const QStringList choices = spec.choices;
                QStringList shown;
                for (const QString &c : choices)
                    shown << (c.isEmpty() ? c : c.left(1).toUpper() + c.mid(1));
                const int idx = asIndex ? cur.toInt() : int(choices.indexOf(cur.toString()));
                form->addCombo(spec.label, shown, std::max(0, idx),
                    [set, key, choices, asIndex](int i) {
                        set(key, asIndex ? QVariant(i) : QVariant(choices.value(i)));
                    });
                break;
            }
            }
        }
    }

    QToolButton *menuButton(QWidget *parent, const QString &text, const QString &iconName, QMenu *menu)
    {
        auto *b = new QToolButton(parent);
        b->setText(text);
        b->setIcon(icon(iconName));
        b->setIconSize(QSize(16, 16));
        b->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        b->setPopupMode(QToolButton::InstantPopup);
        b->setMenu(menu);
        b->setFixedHeight(26);
        b->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        return b;
    }

} // namespace

// The stack of effect cards; reordering by dragging a card's grip.
class EffectStack : public QWidget {
    Q_OBJECT

public:
    explicit EffectStack(QWidget *parent)
        : QWidget(parent)
    {
        m_layout = new QVBoxLayout(this);
        m_layout->setContentsMargins(12, 0, 12, 8);
        m_layout->setSpacing(8);
        setAcceptDrops(true);
    }

    void addCard(QWidget *card)
    {
        m_layout->addWidget(card);
        m_cards << card;
    }

    void clear()
    {
        m_cards.clear();
        while (QLayoutItem *it = m_layout->takeAt(0)) {
            if (QWidget *w = it->widget())
                w->deleteLater();
            delete it;
        }
        m_dropIndex = -1;
    }

    void beginDrag(int index)
    {
        if (index < 0 || index >= m_cards.size())
            return;
        auto *mime = new QMimeData;
        mime->setData(QString::fromLatin1(kMime), QByteArray::number(index));
        auto *drag = new QDrag(this);
        drag->setMimeData(mime);
        QPixmap pm = m_cards[index]->grab();
        drag->setPixmap(pm);
        drag->setHotSpot(QPoint(16, 12));
        drag->exec(Qt::MoveAction);
        m_dropIndex = -1;
        update();
    }

signals:
    void moveRequested(int from, int to);

protected:
    void dragEnterEvent(QDragEnterEvent *e) override
    {
        if (e->mimeData()->hasFormat(QString::fromLatin1(kMime)))
            e->acceptProposedAction();
    }
    void dragMoveEvent(QDragMoveEvent *e) override
    {
        if (!e->mimeData()->hasFormat(QString::fromLatin1(kMime)))
            return;
        m_dropIndex = indexAt(e->position().toPoint().y());
        update();
        e->acceptProposedAction();
    }
    void dragLeaveEvent(QDragLeaveEvent *) override
    {
        m_dropIndex = -1;
        update();
    }
    void dropEvent(QDropEvent *e) override
    {
        const int from = e->mimeData()->data(QString::fromLatin1(kMime)).toInt();
        int to = indexAt(e->position().toPoint().y());
        m_dropIndex = -1;
        update();
        if (to > from)
            --to;
        e->acceptProposedAction();
        if (to != from)
            emit moveRequested(from, to);
    }
    void paintEvent(QPaintEvent *) override
    {
        if (m_dropIndex < 0 || m_cards.isEmpty())
            return;
        int y;
        if (m_dropIndex >= m_cards.size())
            y = m_cards.last()->geometry().bottom() + 4;
        else
            y = m_cards[m_dropIndex]->geometry().top() - 4;
        QPainter p(this);
        p.setPen(Qt::NoPen);
        p.setBrush(Theme::colors().accent);
        p.drawRoundedRect(QRect(12, y - 1, width() - 24, 3), 1.5, 1.5);
    }

private:
    // Insertion index for a y position (before the card whose centre is below it).
    int indexAt(int y) const
    {
        for (int i = 0; i < m_cards.size(); ++i)
            if (y < m_cards[i]->geometry().center().y())
                return i;
        return int(m_cards.size());
    }

    QVBoxLayout *m_layout = nullptr;
    QVector<QWidget *> m_cards;
    int m_dropIndex = -1;
};

EffectsPanel::EffectsPanel(const AppContext &ctx, QWidget *parent)
    : QWidget(parent)
    , m_doc(ctx.doc)
{
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);
    auto *scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    root->addWidget(scroll);
    auto *inner = new QWidget;
    scroll->setWidget(inner);
    auto *v = new QVBoxLayout(inner);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);

    // ---- Toolbar -----------------------------------------------------------------
    auto *bar = new QWidget(inner);
    auto *bl = new QVBoxLayout(bar);
    bl->setContentsMargins(12, 12, 12, 4);
    bl->setSpacing(8);
    auto *row1 = new QHBoxLayout;
    row1->setSpacing(8);
    auto *row2 = new QHBoxLayout;
    row2->setSpacing(8);

    auto *addMenu = new QMenu(this);
    struct Group {
        const char *title;
        QVector<LayerEffect::Type> types;
    };
    using T = LayerEffect::Type;
    const Group groups[] = {
        { QT_TR_NOOP("Blur && Glow"),
            { T::Blur, T::MotionBlur, T::Glow, T::Diffusion, T::Bloom } },
        { QT_TR_NOOP("Colour"), { T::ColorAdjust, T::ColorGrade, T::Tint } },
        { QT_TR_NOOP("Stylize"), { T::Outline, T::Posterize, T::DropShadow } },
        { QT_TR_NOOP("Film"),
            { T::FilmGrain, T::Vignette, T::PaperTexture, T::ChromaticAberration } },
    };
    for (const Group &g : groups) {
        QMenu *sub = addMenu->addMenu(tr(g.title));
        for (T t : g.types) {
            QAction *a = sub->addAction(LayerEffect::typeName(t));
            connect(a, &QAction::triggered, this, [this, t]() { addEffect(t); });
        }
    }
    row1->addWidget(menuButton(bar, tr("Add effect"), QStringLiteral("actions/add"), addMenu));

    auto *presetMenu = new QMenu(this);
    for (EffectPreset pr : allEffectPresets()) {
        QAction *a = presetMenu->addAction(effectPresetName(pr));
        connect(a, &QAction::triggered, this, [this, pr]() {
            if (!m_doc)
                return;
            m_selfEdit = false;
            applyEffectPreset(*m_doc, pr);
            scheduleRebuild();
        });
    }
    row1->addWidget(menuButton(bar, tr("Presets"), QStringLiteral("effects/presets"), presetMenu));
    bl->addLayout(row1);

    auto *adj = new QToolButton(bar);
    adj->setText(tr("Adjustment layer"));
    adj->setIcon(icon(QStringLiteral("layers/adjustment")));
    adj->setIconSize(QSize(16, 16));
    adj->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    adj->setFixedHeight(26);
    adj->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    adj->setToolTip(tr("New adjustment layer: its effects apply to everything below it"));
    connect(adj, &QToolButton::clicked, this, [this]() {
        if (m_doc)
            addAdjustmentLayer(*m_doc);
    });
    row2->addWidget(adj);

    auto *genMenu = new QMenu(this);
    for (GeneratorSettings::Type t : GeneratorSettings::allTypes()) {
        QAction *a = genMenu->addAction(GeneratorSettings::typeName(t));
        connect(a, &QAction::triggered, this, [this, t]() {
            if (m_doc)
                addGeneratorLayer(*m_doc, t);
        });
    }
    genMenu->addSeparator();
    QMenu *particles = genMenu->addMenu(tr("Particle presets"));
    const char *presetNames[] = { "sparkles", "fireworks", "rain", "snow", "dust", "petals" };
    for (const char *pn : presetNames) {
        const QString name = QString::fromLatin1(pn);
        QAction *a = particles->addAction(name.left(1).toUpper() + name.mid(1));
        connect(a, &QAction::triggered, this, [this, name]() {
            if (m_doc)
                addGeneratorLayer(*m_doc, GeneratorSettings::Type::Particles, name);
        });
    }
    row2->addWidget(menuButton(bar, tr("Generator"), QStringLiteral("layers/generator"), genMenu));
    bl->addLayout(row2);
    v->addWidget(bar);

    m_layerLabel = new QLabel(inner);
    m_layerLabel->setProperty("dim", true);
    m_layerLabel->setContentsMargins(12, 4, 12, 0);
    m_layerLabel->setWordWrap(true);
    v->addWidget(m_layerLabel);

    // ---- Generator ----------------------------------------------------------------
    m_generatorHost = new QWidget(inner);
    m_generatorLayout = new QVBoxLayout(m_generatorHost);
    m_generatorLayout->setContentsMargins(0, 0, 0, 0);
    m_generatorLayout->setSpacing(0);
    v->addWidget(m_generatorHost);

    // ---- Effects ------------------------------------------------------------------
    m_effectsHost = new QWidget(inner);
    m_effectsLayout = new QVBoxLayout(m_effectsHost);
    m_effectsLayout->setContentsMargins(0, 0, 0, 0);
    m_effectsLayout->setSpacing(0);
    v->addWidget(m_effectsHost);

    // ---- Camera shake --------------------------------------------------------------
    auto *shakeForm = new OptionsForm(inner);
    shakeForm->addSection(tr("Camera shake"));
    m_shakeEnabled = shakeForm->addCheck(tr("Enabled"), false, [this](bool on) {
        editShake([on](CameraShake &s) { s.enabled = on; }, QStringLiteral("shake-on"));
    });
    struct ShakeDef {
        const char *label;
        double min, max;
        int dec;
    };
    const ShakeDef defs[] = {
        { QT_TR_NOOP("Amplitude"), 0, 300, 1 },
        { QT_TR_NOOP("Rotation"), 0, 10, 2 },
        { QT_TR_NOOP("Frequency"), 0.5, 60, 1 },
        { QT_TR_NOOP("Decay"), 0, 4, 2 },
        { QT_TR_NOOP("Start frame"), 0, 5000, 0 },
        { QT_TR_NOOP("End frame (-1 = end)"), -1, 5000, 0 },
        { QT_TR_NOOP("Seed"), 0, 9999, 0 },
    };
    for (int i = 0; i < 7; ++i) {
        m_shakeSliders[i] = shakeForm->addSlider(
            tr(defs[i].label), defs[i].min, defs[i].max, 0, defs[i].dec, [this, i](double val) {
                if (m_shakeUpdating)
                    return;
                const QString key = QStringLiteral("shake-%1").arg(i);
                editShake(
                    [i, val](CameraShake &s) {
                        switch (i) {
                        case 0:
                            s.amplitude = val;
                            break;
                        case 1:
                            s.rotation = val;
                            break;
                        case 2:
                            s.frequency = val;
                            break;
                        case 3:
                            s.decay = val;
                            break;
                        case 4:
                            s.startFrame = int(val);
                            break;
                        case 5:
                            s.endFrame = int(val);
                            break;
                        default:
                            s.seed = int(val);
                            break;
                        }
                    },
                    key);
            });
    }
    shakeForm->addStretch();
    m_shakeBody = shakeForm;
    v->addWidget(shakeForm, 1);

    if (m_doc) {
        connect(m_doc, &Document::layerChanged, this, [this](Uid uid) {
            if (!m_selfEdit && uid == m_doc->currentLayerUid())
                scheduleRebuild();
        });
        connect(m_doc, &Document::layersChanged, this, [this]() { scheduleRebuild(); });
        connect(m_doc, &Document::currentLayerChanged, this, [this]() { scheduleRebuild(); });
        connect(m_doc, &Document::documentReset, this, [this]() {
            m_collapsed.clear();
            scheduleRebuild();
            refreshShake();
        });
        connect(m_doc, &Document::cameraChanged, this, [this]() { refreshShake(); });
    }
    connect(ThemeNotifier::instance(), &ThemeNotifier::themeChanged, this,
        [this]() { scheduleRebuild(); });
    rebuild();
    refreshShake();
}

Layer *EffectsPanel::layer() const
{
    return m_doc ? m_doc->currentLayer() : nullptr;
}

void EffectsPanel::scheduleRebuild()
{
    if (m_rebuildPending)
        return;
    m_rebuildPending = true;
    QTimer::singleShot(0, this, [this]() {
        m_rebuildPending = false;
        rebuild();
    });
}

void EffectsPanel::edit(
    const QString &text, const std::function<void(Layer &)> &fn, const QString &mergeKey)
{
    Layer *l = layer();
    if (!l || !m_doc)
        return;
    m_selfEdit = true;
    m_doc->modifyLayer(l->uid, text, fn, mergeKey);
    m_selfEdit = false;
}

void EffectsPanel::editShake(const std::function<void(CameraShake &)> &fn, const QString &key)
{
    if (!m_doc || m_shakeUpdating)
        return;
    CameraShake s = m_doc->scene().cameraShake;
    fn(s);
    m_selfEdit = true;
    setCameraShake(*m_doc, s, tr("Edit Camera Shake"), key);
    m_selfEdit = false;
}

void EffectsPanel::refreshShake()
{
    if (!m_doc || !m_shakeEnabled)
        return;
    const CameraShake &s = m_doc->scene().cameraShake;
    m_shakeUpdating = true;
    m_shakeEnabled->setChecked(s.enabled);
    const double vals[7] = { s.amplitude, s.rotation, s.frequency, s.decay, double(s.startFrame),
        double(s.endFrame), double(s.seed) };
    for (int i = 0; i < 7; ++i)
        m_shakeSliders[i]->setValue(vals[i]);
    m_shakeUpdating = false;
    for (int i = 0; i < 7; ++i)
        m_shakeSliders[i]->setEnabled(s.enabled);
}

void EffectsPanel::rebuild()
{
    rebuildGenerator();
    rebuildEffects();
}

static void clearLayout(QLayout *l)
{
    while (QLayoutItem *it = l->takeAt(0)) {
        if (QWidget *w = it->widget()) {
            w->hide();
            w->deleteLater();
        }
        delete it;
    }
}

void EffectsPanel::rebuildGenerator()
{
    clearLayout(m_generatorLayout);
    Layer *l = layer();
    if (!l) {
        m_layerLabel->setText(tr("No layer selected."));
        m_generatorHost->hide();
        return;
    }
    m_layerLabel->setText(QStringLiteral("%1  ·  %2").arg(l->name, layerTypeName(l->type)));
    m_generatorHost->setVisible(l->type == LayerType::Generator);
    if (l->type != LayerType::Generator)
        return;

    auto *form = new OptionsForm(m_generatorHost);
    form->addSection(tr("Generator"));
    QStringList names;
    int cur = 0;
    const QVector<GeneratorSettings::Type> types = GeneratorSettings::allTypes();
    for (int i = 0; i < types.size(); ++i) {
        names << GeneratorSettings::typeName(types[i]);
        if (types[i] == l->generator.type)
            cur = i;
    }
    form->addCombo(tr("Type"), names, cur, [this, types](int i) {
        if (i < 0 || i >= types.size())
            return;
        edit(tr("Change Generator Type"), [t = types[i]](Layer &x) {
            if (x.generator.type != t)
                x.generator = GeneratorSettings::create(t);
        });
        scheduleRebuild();
    });
    addParamEditors(form, GeneratorSettings::paramSpecs(l->generator.type), l->generator.params,
        [this](const QString &key, const QVariant &val) {
            edit(
                tr("Edit Generator"), [key, val](Layer &x) { x.generator.params[key] = val; },
                QStringLiteral("gen-%1").arg(key));
        });
    form->setEnabled(!l->locked);
    m_generatorLayout->addWidget(form);
}

void EffectsPanel::rebuildEffects()
{
    clearLayout(m_effectsLayout);
    m_stack = nullptr;
    Layer *l = layer();
    m_effectsHost->setVisible(l != nullptr);
    if (!l)
        return;

    auto *head = new OptionsForm(m_effectsHost);
    head->addSection(tr("Effects"));
    m_effectsLayout->addWidget(head);

    if (l->effects.isEmpty()) {
        auto *note = new QLabel(tr("No effects. Use Add effect or Presets."));
        note->setProperty("dim", true);
        note->setWordWrap(true);
        note->setContentsMargins(12, 0, 12, 8);
        m_effectsLayout->addWidget(note);
        return;
    }

    QVector<bool> &collapsed = m_collapsed[l->uid];
    collapsed.resize(l->effects.size());
    const ThemeColors &c = Theme::colors();
    m_stack = new EffectStack(m_effectsHost);
    connect(m_stack, &EffectStack::moveRequested, this,
        [this](int from, int to) { moveEffect(from, to); });
    for (int i = 0; i < l->effects.size(); ++i) {
        const LayerEffect &fx = l->effects[i];
        auto *card = new QFrame;
        card->setObjectName(QStringLiteral("effectCard"));
        card->setStyleSheet(QStringLiteral(
            "#effectCard { background: %1; border: 1px solid %2; border-radius: 6px; }")
                                .arg(c.panelAlt.name(), c.border.name()));
        auto *cv = new QVBoxLayout(card);
        cv->setContentsMargins(6, 4, 6, 4);
        cv->setSpacing(2);
        auto *hr = new QHBoxLayout;
        hr->setSpacing(2);
        auto *grip = new GripLabel(card);
        connect(grip, &GripLabel::dragStarted, this, [this, i]() {
            if (m_stack)
                m_stack->beginDrag(i);
        });
        hr->addWidget(grip);
        auto *fold = iconButton(
            card, collapsed[i] ? QStringLiteral("actions/collapse") : QStringLiteral("actions/expand"),
            collapsed[i] ? tr("Expand") : tr("Collapse"));
        connect(fold, &QToolButton::clicked, this, [this, i]() {
            Layer *cl = layer();
            if (!cl)
                return;
            QVector<bool> &col = m_collapsed[cl->uid];
            col.resize(cl->effects.size());
            col[i] = !col[i];
            scheduleRebuild();
        });
        hr->addWidget(fold);
        auto *en = new QCheckBox(LayerEffect::typeName(fx.type));
        en->setChecked(fx.enabled);
        connect(en, &QCheckBox::toggled, this, [this, i](bool on) { setEffectEnabled(i, on); });
        hr->addWidget(en, 1);
        auto *del = iconButton(card, QStringLiteral("actions/delete"), tr("Remove effect"));
        connect(del, &QToolButton::clicked, this, [this, i]() { removeEffect(i); });
        hr->addWidget(del);
        cv->addLayout(hr);
        if (!collapsed[i]) {
            auto *pf = new OptionsForm(card);
            pf->layout()->setContentsMargins(0, 2, 0, 2);
            addParamEditors(pf, LayerEffect::paramSpecs(fx.type), fx.params,
                [this, i](const QString &key, const QVariant &val) { setEffectParam(i, key, val); });
            cv->addWidget(pf);
        }
        m_stack->addCard(card);
    }
    m_stack->setEnabled(!l->locked);
    m_effectsLayout->addWidget(m_stack);
}

void EffectsPanel::addEffect(LayerEffect::Type type)
{
    if (!m_doc)
        return;
    Layer *l = layer();
    if (l && l->locked)
        return;
    const QString text = tr("Add %1 Effect").arg(LayerEffect::typeName(type));
    // With no layer selected, the new adjustment layer and the effect are one undo step.
    const bool macro = !l;
    if (macro) {
        m_doc->beginMacro(text);
        addAdjustmentLayer(*m_doc);
        l = layer();
    }
    if (l)
        edit(text, [type](Layer &x) { x.effects.push_back(LayerEffect::create(type)); });
    if (macro)
        m_doc->endMacro();
    scheduleRebuild();
}

void EffectsPanel::removeEffect(int index)
{
    Layer *l = layer();
    if (!l || index < 0 || index >= l->effects.size())
        return;
    QVector<bool> &col = m_collapsed[l->uid];
    if (index < col.size())
        col.removeAt(index);
    edit(tr("Remove Effect"), [index](Layer &x) { x.effects.removeAt(index); });
    scheduleRebuild();
}

void EffectsPanel::moveEffect(int from, int to)
{
    Layer *l = layer();
    if (!l || from < 0 || to < 0 || from >= l->effects.size() || to >= l->effects.size()
        || from == to)
        return;
    QVector<bool> &col = m_collapsed[l->uid];
    if (from < col.size() && to < col.size())
        col.move(from, to);
    edit(tr("Reorder Effects"), [from, to](Layer &x) { x.effects.move(from, to); });
    scheduleRebuild();
}

void EffectsPanel::setEffectEnabled(int index, bool enabled)
{
    Layer *l = layer();
    if (!l || index < 0 || index >= l->effects.size() || l->effects[index].enabled == enabled)
        return;
    edit(enabled ? tr("Enable Effect") : tr("Disable Effect"),
        [index, enabled](Layer &x) { x.effects[index].enabled = enabled; });
}

void EffectsPanel::setEffectParam(int index, const QString &key, const QVariant &value)
{
    Layer *l = layer();
    if (!l || index < 0 || index >= l->effects.size())
        return;
    edit(
        tr("Edit Effect"), [index, key, value](Layer &x) { x.effects[index].params[key] = value; },
        QStringLiteral("fx-%1-%2").arg(index).arg(key));
}

WP_REGISTER_PANEL({ "effects", QT_TRANSLATE_NOOP("wp::Panels", "Effects"), Qt::RightDockWidgetArea,
    false, 22, "right-top", [](const AppContext &ctx, QWidget *parent) -> QWidget * {
        return new EffectsPanel(ctx, parent);
    } })

} // namespace wp

#include "EffectsPanel.moc"
