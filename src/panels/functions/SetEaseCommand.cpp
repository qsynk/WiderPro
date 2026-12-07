// Animation > Set Ease for Selected Keys...

#include "app/CommandRegistry.h"
#include "core/Document.h"
#include "panels/functions/FunctionCurvesPanel.h"

#include <QCoreApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QMainWindow>
#include <QSpinBox>
#include <QVBoxLayout>

namespace wp {

namespace {

    int s_easeOut = 40;
    int s_easeIn = 40;

    QString tr(const char *text)
    {
        return QCoreApplication::translate("wp::SetEaseDialog", text);
    }

    void runSetEase(const AppContext &ctx)
    {
        Document *doc = ctx.doc;
        if (!doc)
            return;
        Layer *layer = doc->currentLayer();
        if (!layer)
            return;
        const CellSelection sel = doc->effectiveCellSelection();
        int from = doc->currentFrame(), to = doc->currentFrame();
        if (!sel.isEmpty()) {
            from = sel.from;
            to = sel.to;
        }

        QDialog dlg(ctx.window);
        dlg.setWindowTitle(tr("Set Ease for Selected Keys"));
        auto *v = new QVBoxLayout(&dlg);
        auto *note = new QLabel(
            tr("Sets the Bezier handle length of every key of the current layer between frames %1 and %2.")
                .arg(from + 1)
                .arg(to + 1),
            &dlg);
        note->setWordWrap(true);
        note->setProperty("dim", true);
        v->addWidget(note);
        auto *form = new QFormLayout;
        auto *outSpin = new QSpinBox(&dlg);
        outSpin->setRange(0, 100);
        outSpin->setSuffix(QStringLiteral(" %"));
        outSpin->setValue(s_easeOut);
        outSpin->setToolTip(tr("Slow departure from each key"));
        auto *inSpin = new QSpinBox(&dlg);
        inSpin->setRange(0, 100);
        inSpin->setSuffix(QStringLiteral(" %"));
        inSpin->setValue(s_easeIn);
        inSpin->setToolTip(tr("Slow arrival into each key"));
        form->addRow(tr("Ease out"), outSpin);
        form->addRow(tr("Ease in"), inSpin);
        v->addLayout(form);
        auto *box = new QDialogButtonBox(
            QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
        v->addWidget(box);
        QObject::connect(box, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
        QObject::connect(box, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
        if (dlg.exec() != QDialog::Accepted)
            return;
        s_easeOut = outSpin->value();
        s_easeIn = inSpin->value();
        FunctionCurvesPanel::applyEaseToRange(doc, layer->uid, from, to, s_easeOut, s_easeIn);
    }

} // namespace

WP_REGISTER_COMMAND({ "anim.setEase",
    QT_TRANSLATE_NOOP("wp::Commands", "Set Ease for Selected Keys..."), "Animation", 240, {},
    [](const AppContext &ctx) { runSetEase(ctx); },
    [](const AppContext &ctx) { return ctx.doc && ctx.doc->currentLayer(); }, {},
    "actions/ease" })

} // namespace wp
