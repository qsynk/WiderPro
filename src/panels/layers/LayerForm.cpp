#include "panels/layers/LayerForm.h"

#include "app/LayerOps.h"
#include "canvas/CanvasView.h"
#include "panels/layers/BlendChoice.h"
#include "panels/layers/SwatchRow.h"
#include "widgets/OptionsForm.h"
#include "tools/symbols/InstanceForm.h"

#include <QCheckBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QSignalBlocker>
#include <QVBoxLayout>

namespace wp {

LayerForm::LayerForm(Document *doc, CanvasView *canvas, QWidget *parent)
    : QWidget(parent)
    , m_doc(doc)
{
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    m_form = new OptionsForm(this);
    root->addWidget(m_form);
    m_drag = layerops::newDragSerial();

    m_heading = m_form->addNote(QString());
    m_name = new QLineEdit(m_form);
    m_name->setObjectName(QStringLiteral("layerName"));
    m_name->setPlaceholderText(tr("Name"));
    connect(m_name, &QLineEdit::editingFinished, this, [this]() {
        const QString name = m_name->text().trimmed();
        const Layer *l = m_doc ? m_doc->currentLayer() : nullptr;
        if (l && !name.isEmpty() && name != l->name)
            m_doc->modifyLayer(l->uid, tr("Rename Layer"), [name](Layer &x) { x.name = name; });
    });
    m_form->addFullWidthWidget(m_name);

    m_label = new SwatchRow(tr("Colour label"), false, m_form);
    m_label->setObjectName(QStringLiteral("layerLabel"));
    connect(m_label, &SwatchRow::picked, this, [this](const QColor &colour) {
        apply(tr("Set Layer Colour Label"), [colour](Layer &x) { x.tagColor = colour; });
    });
    m_form->addFullWidthWidget(m_label);

    m_blend = new BlendChoice(canvas, m_form);
    connect(m_blend, &QComboBox::activated, this, [this](int i) {
        apply(tr("Set Blend Mode"), [i](Layer &x) {
            if (i != int(BlendMode::PassThrough) || x.isContainer())
                x.blend = BlendMode(i);
        });
    });
    m_form->addFullWidthWidget(m_blend);

    m_form->addFullWidthWidget(new InstanceForm(doc, m_form)); // Seen for instances only

    auto *opacityRow = new QWidget(m_form);
    auto *ol = new QHBoxLayout(opacityRow);
    ol->setContentsMargins(0, 0, 0, 0);
    ol->setSpacing(kit::px(4));
    m_opacity = new SliderSpin(0, 100, 100, 0, opacityRow);
    m_opacity->setLabel(tr("Opacity"));
    m_opacity->setSuffix(QStringLiteral("%"));
    m_opacity->setDefaultValue(100);
    connect(m_opacity, &SliderSpin::valueChanged, this, [this](double v) {
        if (m_doc)
            layerops::setOpacity(*m_doc, targets(), v, m_drag);
    });
    connect(m_opacity, &SliderSpin::editingFinished, this,
        [this]() { m_drag = layerops::newDragSerial(); });
    ol->addWidget(m_opacity, 1);
    auto *key = new kit::IconButton(QStringLiteral("actions/keyframe"),
        tr("Opacity key\nAdd or remove a keyframe at this frame."), opacityRow);
    key->setCheckable(true);
    key->setExtent(26);
    connect(key, &QToolButton::clicked, this, &LayerForm::toggleOpacityKey);
    m_key = key;
    ol->addWidget(key);
    m_form->addFullWidthWidget(opacityRow);

    m_tint = new SwatchRow(tr("Tint"), true, m_form);
    m_tint->setObjectName(QStringLiteral("layerTint"));
    connect(m_tint, &SwatchRow::picked, this, [this](const QColor &colour) {
        apply(tr("Set Layer Tint"), [colour](Layer &x) {
            if (x.type != LayerType::Adjustment)
                x.tint = colour;
        });
    });
    m_form->addFullWidthWidget(m_tint);
    m_tintAmount = m_form->addSlider(
        tr("Tint strength"), 0, 100, 50, 0,
        [this](double v) {
            if (m_doc && !m_updating)
                layerops::modifyDragged(
                    *m_doc, targets(), tr("Set Layer Tint"),
                    [v](Layer &x) { x.tintAmount = v / 100.0; }, m_drag);
        },
        QStringLiteral("%"));
    connect(m_tintAmount, &SliderSpin::editingFinished, this,
        [this]() { m_drag = layerops::newDragSerial(); });

    auto check = [this](const QString &text, const QString &tip, const char *name,
                     const std::function<void(bool)> &changed) {
        QCheckBox *box = m_form->addCheck(
            text, false,
            [this, changed](bool on) {
                if (!m_updating)
                    changed(on);
            },
            tip);
        box->setObjectName(QString::fromLatin1(name));
        return box;
    };
    auto flag = [this](const QString &text, bool Layer::*member) {
        return [this, text, member](bool on) {
            apply(text, [member, on](Layer &x) { x.*member = on; });
        };
    };
    m_visible = check(tr("Visible"), {}, "layerVisible", flag(tr("Toggle Visibility"), &Layer::visible));
    m_lock = check(tr("Lock"), tr("Nothing on the layer can be changed."), "layerLocked",
        flag(tr("Toggle Lock"), &Layer::locked));
    m_lockAlpha = check(tr("Lock transparency"), tr("Paint only where there is already paint."),
        "layerLockAlpha", flag(tr("Lock Transparent Pixels"), &Layer::lockAlpha));
    m_clip = check(tr("Clip to layer below"), tr("Shows only where the layer below has paint."),
        "layerClip", flag(tr("Clip to Layer Below"), &Layer::clipToBelow));
    m_mask = check(tr("Mask"), tr("Paint on the mask to show and hide parts of the layer."),
        "layerMask", [this](bool on) {
            apply(tr("Layer Mask"), [on](Layer &x) {
                if (x.isEffectivelyLocked())
                    return;
                if (on && !x.mask) {
                    x.mask = LayerMask();
                    x.mask->fill(true);
                } else if (x.mask) {
                    x.mask->enabled = on; // Switched off, the painted mask is kept
                }
            });
        });
    m_draft = check(tr("Draft"), tr("Seen while drawing, left out of exports and fills."),
        "layerDraft", flag(tr("Draft Layer"), &Layer::draft));
    m_reference = check(tr("Reference"), tr("Fill and wand read its lines."), "layerReference",
        flag(tr("Reference Layer"), &Layer::reference));
    m_follow = check(tr("Follow scene length"),
        tr("The last drawing is held to the end, also when the scene gets longer."),
        "layerFollow", [this](bool on) {
            if (m_doc)
                layerops::setFollowLength(*m_doc, targets(), on);
        });
    m_loop = check(tr("Loop drawings"), tr("The drawings play over and over to the end."),
        "layerLoop", [this](bool on) {
            if (m_doc)
                layerops::setLoop(*m_doc, targets(), on);
        });

    if (m_doc) {
        connect(m_doc, &Document::currentLayerChanged, this, &LayerForm::refresh);
        connect(m_doc, &Document::layersChanged, this, &LayerForm::refresh);
        connect(m_doc, &Document::documentReset, this, &LayerForm::refresh);
        connect(m_doc, &Document::layerChanged, this, &LayerForm::refresh);
        connect(m_doc, &Document::currentFrameChanged, this, &LayerForm::refresh);
    }
    refresh();
}

QVector<Uid> LayerForm::targets() const
{
    return m_doc ? layerops::targets(*m_doc, m_doc->currentLayerUid()) : QVector<Uid>();
}

void LayerForm::apply(const QString &text, const std::function<void(Layer &)> &fn)
{
    if (m_doc && !m_updating)
        layerops::modify(*m_doc, targets(), text, fn);
}

void LayerForm::toggleOpacityKey()
{
    const Layer *l = m_doc ? m_doc->currentLayer() : nullptr;
    if (!l)
        return;
    const int frame = m_doc->currentFrame();
    const bool has = l->transform.channel(Channel::Opacity).hasKey(frame);
    m_doc->modifyTransform(
        l->uid, has ? tr("Delete Keyframe") : tr("Insert Keyframe"),
        [frame, has](LayerTransform &t) {
            AnimatedValue &a = t.channel(Channel::Opacity);
            if (has)
                a.removeKey(frame);
            else
                a.setKey(frame, a.valueAt(frame));
        });
    refresh();
}

void LayerForm::refresh()
{
    const Layer *l = m_doc ? m_doc->currentLayer() : nullptr;
    setEnabled(l != nullptr);
    if (!l)
        return;
    m_updating = true;
    const int chosen = int(targets().size());
    m_heading->setText(chosen > 1 ? tr("%n layers", nullptr, chosen)
                                  : layerTypeName(l->type));
    if (!m_name->hasFocus() || !m_name->isModified())
        m_name->setText(l->name);
    m_name->setEnabled(chosen == 1);
    m_label->setCurrent(l->tagColor);
    {
        QSignalBlocker b(m_blend);
        m_blend->setContainer(l->isContainer());
        m_blend->setCurrentIndex(int(l->blend));
    }
    const AnimatedValue &opacity = l->transform.channel(Channel::Opacity);
    m_opacity->setValue(opacity.valueAt(m_doc->currentFrame()));
    static_cast<QAbstractButton *>(m_key)->setChecked(opacity.hasKey(m_doc->currentFrame()));
    const bool drawing = l->isDrawingLayer();
    m_tint->setVisible(l->type != LayerType::Adjustment);
    m_tint->setCurrent(l->tint);
    m_tintAmount->setVisible(l->tint.isValid() && l->type != LayerType::Adjustment);
    m_tintAmount->setValue(l->tintAmount * 100.0);
    m_visible->setChecked(l->visible);
    m_lock->setChecked(l->locked);
    m_lockAlpha->setChecked(l->lockAlpha);
    m_lockAlpha->setVisible(drawing);
    m_clip->setChecked(l->clipToBelow);
    m_mask->setChecked(l->hasActiveMask());
    m_mask->setEnabled(!l->isEffectivelyLocked());
    m_draft->setChecked(l->draft);
    m_reference->setChecked(l->reference);
    m_follow->setChecked(l->followLength);
    m_follow->setVisible(drawing);
    m_loop->setChecked(l->playback.mode != CelPlayback::Mode::Normal);
    m_loop->setVisible(drawing);
    m_updating = false;
}

} // namespace wp
