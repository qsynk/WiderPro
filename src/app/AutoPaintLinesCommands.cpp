// Drawing > Clean Up > Autopaint Lines (roadmap G143): automatically colours
// lines from their surrounding painted areas.

#include "app/CommandRegistry.h"
#include "tools/inkpaint/AutoPaintLines.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QMainWindow>
#include <QMessageBox>
#include <QStatusBar>
#include <QVBoxLayout>

namespace {

using wp::AppContext;
namespace apl = wp::autopaintlines;
using wp::fillops::ApplyTo;

bool canAutoPaintLines(const AppContext &c)
{
    return c.doc && c.doc->currentLayer() && c.doc->currentLayer()->isDrawingLayer();
}

void runAutoPaintLinesDialog(const AppContext &c)
{
    if (!c.doc)
        return;

    static apl::Options saved;
    QDialog dlg(c.window);
    dlg.setWindowTitle(QObject::tr("Autopaint Lines"));
    auto *root = new QVBoxLayout(&dlg);
    auto *form = new QFormLayout;
    root->addLayout(form);

    auto *scope = new QComboBox(&dlg);
    scope->addItem(QObject::tr("Current drawing"), int(ApplyTo::Current));
    scope->addItem(QObject::tr("Cell selection range"), int(ApplyTo::CellRange));
    scope->addItem(QObject::tr("All drawings of the layer"), int(ApplyTo::AllDrawings));
    scope->addItem(QObject::tr("All visible layers at this frame"), int(ApplyTo::VisibleLayers));
    if (const int i = scope->findData(int(saved.applyTo)); i >= 0)
        scope->setCurrentIndex(i);

    auto *targetLines = new QComboBox(&dlg);
    targetLines->addItem(
        QObject::tr("Colour lines (preserve black outlines)"), int(apl::TargetLines::ColourLines));
    targetLines->addItem(
        QObject::tr("Current swatch only"), int(apl::TargetLines::CurrentSwatchOnly));
    targetLines->addItem(QObject::tr("All lines"), int(apl::TargetLines::AllLines));
    targetLines->setCurrentIndex(int(saved.targetLines));

    auto *pickRule = new QComboBox(&dlg);
    pickRule->addItem(QObject::tr("Dominant surrounding colour"), int(apl::PickRule::Dominant));
    pickRule->addItem(
        QObject::tr("Darker surrounding colour (shadow edge)"), int(apl::PickRule::Darker));
    pickRule->addItem(
        QObject::tr("Lighter surrounding colour (highlight edge)"), int(apl::PickRule::Lighter));
    pickRule->setCurrentIndex(int(saved.pickRule));

    auto *radius = new QDoubleSpinBox(&dlg);
    radius->setRange(1.0, 64.0);
    radius->setDecimals(1);
    radius->setSingleStep(1.0);
    radius->setValue(saved.sampleRadius);
    radius->setSuffix(QObject::tr(" px"));

    auto *refer = new QCheckBox(
        QObject::tr("Sample paint from other visible drawing layers"), &dlg);
    refer->setChecked(saved.includeReferLayers);

    auto *prot = new QCheckBox(QObject::tr("Respect protected colours"), &dlg);
    prot->setChecked(saved.respectProtected);

    auto *addSwatches = new QCheckBox(
        QObject::tr("Add missing swatches for bitmap paint colours"), &dlg);
    addSwatches->setChecked(saved.createMissingSwatches);

    form->addRow(QObject::tr("Apply to"), scope);
    form->addRow(QObject::tr("Lines to colour"), targetLines);
    form->addRow(QObject::tr("Pick colour"), pickRule);
    form->addRow(QObject::tr("Sample radius"), radius);
    form->addRow(refer);
    form->addRow(prot);
    form->addRow(addSwatches);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    root->addWidget(buttons);

    if (dlg.exec() != QDialog::Accepted)
        return;

    apl::Options opts = saved;
    opts.applyTo = ApplyTo(scope->currentData().toInt());
    opts.targetLines = apl::TargetLines(targetLines->currentData().toInt());
    opts.pickRule = apl::PickRule(pickRule->currentData().toInt());
    opts.sampleRadius = radius->value();
    opts.includeReferLayers = refer->isChecked();
    opts.respectProtected = prot->isChecked();
    opts.createMissingSwatches = addSwatches->isChecked();
    saved = opts;

    const apl::Result res = apl::autoPaintLines(*c.doc, opts);
    if (!res.applied) {
        if (c.window)
            QMessageBox::information(c.window, QObject::tr("Autopaint Lines"), res.error);
        return;
    }
    if (c.window && c.window->statusBar())
        c.window->statusBar()->showMessage(res.message, 5000);
}

} // namespace

WP_REGISTER_COMMAND({ "drawing.autoPaintLines",
    QT_TRANSLATE_NOOP("wp::Commands", "Autopaint Lines..."), "Drawing/Clean Up", 722, {},
    runAutoPaintLinesDialog, canAutoPaintLines })
