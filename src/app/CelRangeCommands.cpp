// "Apply Filter to Cels..." and "Transform Cels..." (roadmap G186): bake an
// image effect into, or transform, every distinct drawing in the timeline's
// cell selection (or the whole current layer when nothing is selected).

#include "app/CelRangeOps.h"
#include "app/CommandRegistry.h"
#include "core/Document.h"
#include "panels/effects/ParamEditors.h"
#include "widgets/OptionsForm.h"

#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QLabel>
#include <QMainWindow>
#include <QMessageBox>
#include <QVBoxLayout>

#include <memory>

namespace {

using wp::AppContext;

struct Target {
    QVector<wp::Uid> layers;
    int from = -1;
    int to = -1; // from < 0: every drawing of the layers
};

Target targetOf(const AppContext &c)
{
    Target t;
    const wp::CellSelection &sel = c.doc->cellSelection();
    if (!sel.isEmpty()) {
        t.layers = sel.layers;
        t.from = sel.from;
        t.to = sel.to;
    } else if (c.doc->currentLayer()) {
        t.layers = { c.doc->currentLayerUid() };
    }
    return t;
}

bool hasDrawingTarget(const AppContext &c)
{
    if (!c.doc)
        return false;
    for (wp::Uid uid : targetOf(c).layers)
        if (const wp::Layer *l = c.doc->scene().findLayer(uid);
            l && l->isDrawingLayer() && !l->isEffectivelyLocked())
            return true;
    return false;
}

QString rangeText(const Target &t)
{
    return t.from < 0 ? QObject::tr("all drawings of the current layer")
                      : QObject::tr("frames %1 to %2 of %3 layer(s)")
                            .arg(t.from + 1)
                            .arg(t.to + 1)
                            .arg(t.layers.size());
}

void applyFilterDialog(const AppContext &c)
{
    const Target target = targetOf(c);
    QDialog dlg(c.window);
    dlg.setWindowTitle(QObject::tr("Apply Filter to Cels"));
    auto *v = new QVBoxLayout(&dlg);
    v->addWidget(new QLabel(QObject::tr("Bakes the filter into the bitmap art of every distinct "
                                        "drawing in %1. Vector art is not changed.")
                                .arg(rangeText(target))));
    auto *typeBox = new QComboBox(&dlg);
    QVector<wp::LayerEffect::Type> types;
    for (wp::LayerEffect::Type t : wp::LayerEffect::allTypes())
        if (wp::LayerEffect::isImageEffect(t)) {
            typeBox->addItem(wp::LayerEffect::typeName(t));
            types << t;
        }
    v->addWidget(typeBox);
    auto *host = new QWidget(&dlg);
    auto *hostLayout = new QVBoxLayout(host);
    hostLayout->setContentsMargins(0, 0, 0, 0);
    v->addWidget(host);
    auto effect = std::make_shared<wp::LayerEffect>(wp::LayerEffect::create(types.first()));
    auto rebuild = [&, effect]() {
        while (QLayoutItem *it = hostLayout->takeAt(0)) {
            delete it->widget();
            delete it;
        }
        *effect = wp::LayerEffect::create(types.value(typeBox->currentIndex()));
        auto *form = new wp::OptionsForm(host);
        wp::addEffectParamEditors(form, wp::LayerEffect::paramSpecs(effect->type), effect->params,
            c.doc, [effect](const QString &key, const QVariant &val) { effect->params[key] = val; });
        hostLayout->addWidget(form);
    };
    QObject::connect(typeBox, &QComboBox::currentIndexChanged, &dlg, rebuild);
    rebuild();
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    v->addWidget(buttons);
    if (dlg.exec() != QDialog::Accepted)
        return;
    const wp::CelRangeResult r
        = wp::applyFilterToCels(*c.doc, target.layers, target.from, target.to, *effect);
    if (!r.error.isEmpty())
        QMessageBox::warning(c.window, QObject::tr("Apply Filter to Cels"), r.error);
}

void transformDialog(const AppContext &c)
{
    const Target target = targetOf(c);
    QDialog dlg(c.window);
    dlg.setWindowTitle(QObject::tr("Transform Cels"));
    auto *v = new QVBoxLayout(&dlg);
    v->addWidget(new QLabel(QObject::tr("Transforms the vector and bitmap art of every distinct "
                                        "drawing in %1.")
                                .arg(rangeText(target))));
    auto *form = new QFormLayout;
    auto spin = [&](double min, double max, double value, int decimals) {
        auto *s = new QDoubleSpinBox(&dlg);
        s->setRange(min, max);
        s->setDecimals(decimals);
        s->setValue(value);
        return s;
    };
    auto *dx = spin(-10000, 10000, 0, 1);
    auto *dy = spin(-10000, 10000, 0, 1);
    auto *sx = spin(1, 1000, 100, 1);
    auto *sy = spin(1, 1000, 100, 1);
    auto *rot = spin(-360, 360, 0, 1);
    form->addRow(QObject::tr("Offset X"), dx);
    form->addRow(QObject::tr("Offset Y"), dy);
    form->addRow(QObject::tr("Scale X (%)"), sx);
    form->addRow(QObject::tr("Scale Y (%)"), sy);
    form->addRow(QObject::tr("Rotation (degrees)"), rot);
    v->addLayout(form);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    v->addWidget(buttons);
    if (dlg.exec() != QDialog::Accepted)
        return;
    wp::CelTransform t;
    t.offset = QPointF(dx->value(), dy->value());
    t.scaleX = sx->value() / 100.0;
    t.scaleY = sy->value() / 100.0;
    t.rotation = rot->value();
    wp::transformCels(*c.doc, target.layers, target.from, target.to, t);
}

} // namespace

WP_REGISTER_COMMAND({ "timeline.applyFilterToCels",
    QT_TRANSLATE_NOOP("wp::Commands", "Apply Filter to Cels..."), "Timeline", 450, {},
    applyFilterDialog, hasDrawingTarget })

WP_REGISTER_COMMAND({ "timeline.transformCels", QT_TRANSLATE_NOOP("wp::Commands", "Transform Cels..."),
    "Timeline", 451, {}, transformDialog, hasDrawingTarget })
