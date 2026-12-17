// Scene > Optimize Palettes and Drawings... (G138).

#include "app/CommandRegistry.h"
#include "app/MainWindow.h"
#include "app/OptimizeOps.h"
#include "app/Theme.h"
#include "canvas/CanvasView.h"
#include "core/Document.h"

#include <QCheckBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFrame>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

namespace wp {

namespace {

    void showOptimizeDialog(const AppContext &ctx)
    {
        if (!ctx.doc)
            return;

        QDialog dlg(ctx.window);
        dlg.setWindowTitle(QObject::tr("Optimize Palettes and Drawings"));
        dlg.setMinimumWidth(380);

        auto *root = new QVBoxLayout(&dlg);
        root->setSpacing(10);

        auto *intro = new QLabel(
            QObject::tr("Clean up unused or duplicate swatches and drawings in the current scene. "
                        "All changes can be undone in a single step."),
            &dlg);
        intro->setWordWrap(true);
        root->addWidget(intro);

        auto *cbUnusedSwatches = new QCheckBox(QObject::tr("Remove unused swatches"), &dlg);
        cbUnusedSwatches->setChecked(true);
        auto *cbKeepProtected = new QCheckBox(QObject::tr("Keep protected swatches"), &dlg);
        cbKeepProtected->setChecked(true);
        cbKeepProtected->setContentsMargins(20, 0, 0, 0);
        auto *cbMergeSwatches = new QCheckBox(
            QObject::tr("Merge duplicate swatches and remap strokes/fills"), &dlg);
        cbMergeSwatches->setChecked(true);
        auto *cbUnusedDrawings
            = new QCheckBox(QObject::tr("Remove unused (unexposed) drawings"), &dlg);
        cbUnusedDrawings->setChecked(true);
        auto *cbMergeDrawings = new QCheckBox(
            QObject::tr("Merge identical drawings on the same layer"), &dlg);
        cbMergeDrawings->setChecked(true);

        root->addWidget(cbUnusedSwatches);
        root->addWidget(cbKeepProtected);
        root->addWidget(cbMergeSwatches);
        root->addWidget(cbUnusedDrawings);
        root->addWidget(cbMergeDrawings);

        auto *sep = new QFrame(&dlg);
        sep->setFrameShape(QFrame::HLine);
        root->addWidget(sep);

        auto *summary = new QLabel(&dlg);
        summary->setWordWrap(true);
        root->addWidget(summary);

        auto *buttons
            = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
        QPushButton *okBtn = buttons->button(QDialogButtonBox::Ok);
        okBtn->setText(QObject::tr("Optimize"));
        root->addWidget(buttons);

        auto currentOptions = [&]() {
            OptimizeOptions opts;
            opts.removeUnusedSwatches = cbUnusedSwatches->isChecked();
            opts.keepProtectedSwatches = cbKeepProtected->isChecked();
            opts.mergeDuplicateSwatches = cbMergeSwatches->isChecked();
            opts.removeUnusedDrawings = cbUnusedDrawings->isChecked();
            opts.mergeIdenticalDrawings = cbMergeDrawings->isChecked();
            return opts;
        };

        auto refreshPreview = [&]() {
            cbKeepProtected->setEnabled(
                cbUnusedSwatches->isChecked() || cbMergeSwatches->isChecked());
            const OptimizeReport r = analyzeScene(ctx.doc->scene(), currentOptions());
            okBtn->setEnabled(r.hasChanges());
            if (!r.hasChanges()) {
                summary->setText(QObject::tr("No unused or duplicate items found with the selected "
                                             "options."));
                return;
            }
            QStringList lines;
            if (r.mergedSwatches > 0)
                lines << QObject::tr("• Merge %1 duplicate swatch(es) (%2 colour reference(s) "
                                     "remapped)")
                             .arg(r.mergedSwatches)
                             .arg(r.remappedColorRefs);
            if (r.unusedSwatches > 0)
                lines << QObject::tr("• Remove %1 unused swatch(es)").arg(r.unusedSwatches);
            if (r.mergedDrawings > 0)
                lines << QObject::tr("• Merge %1 identical drawing(s) (%2 exposure cell(s) "
                                     "remapped)")
                             .arg(r.mergedDrawings)
                             .arg(r.remappedCells);
            if (r.unusedDrawings > 0)
                lines << QObject::tr("• Remove %1 unused drawing(s)").arg(r.unusedDrawings);
            summary->setText(lines.join(QLatin1Char('\n')));
        };

        QObject::connect(cbUnusedSwatches, &QCheckBox::toggled, &dlg, refreshPreview);
        QObject::connect(cbKeepProtected, &QCheckBox::toggled, &dlg, refreshPreview);
        QObject::connect(cbMergeSwatches, &QCheckBox::toggled, &dlg, refreshPreview);
        QObject::connect(cbUnusedDrawings, &QCheckBox::toggled, &dlg, refreshPreview);
        QObject::connect(cbMergeDrawings, &QCheckBox::toggled, &dlg, refreshPreview);
        QObject::connect(buttons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
        QObject::connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);

        refreshPreview();
        if (dlg.exec() != QDialog::Accepted)
            return;

        const OptimizeReport r = optimizeScene(ctx.doc, currentOptions());
        if (ctx.canvas)
            ctx.canvas->update();
        if (auto *mw = qobject_cast<MainWindow *>(ctx.window)) {
            mw->showStatus(QObject::tr("Optimized scene: %1 swatches cleaned, %2 drawings cleaned")
                               .arg(r.unusedSwatches + r.mergedSwatches)
                               .arg(r.unusedDrawings + r.mergedDrawings));
        }
    }

} // namespace

WP_REGISTER_COMMAND({ "scene.optimize",
    QT_TRANSLATE_NOOP("wp::Commands", "Optimize Palettes and Drawings..."), "Scene", 850, {},
    [](const AppContext &ctx) { showOptimizeDialog(ctx); },
    [](const AppContext &ctx) { return ctx.doc != nullptr; } })

} // namespace wp
