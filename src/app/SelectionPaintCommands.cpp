#include "app/CommandRegistry.h"
#include "tools/ToolManager.h"
#include "tools/select/SelectionPaint.h"

#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QMainWindow>
#include <QMessageBox>
#include <QSpinBox>

namespace wp {
namespace {
    bool quickMask(const AppContext &c)
    {
        return c.tools && c.tools->currentTool()
            && c.tools->currentTool()->id() == QLatin1String("selectionpen");
    }

    void outline(const AppContext &c)
    {
        if (!c.doc || !c.doc->hasSelection())
            return;
        QDialog dlg(c.window);
        dlg.setWindowTitle(QObject::tr("Outline Selection"));
        auto *layout = new QFormLayout(&dlg);
        auto *width = new QSpinBox;
        width->setRange(1, 500);
        width->setValue(3);
        width->setSuffix(QObject::tr(" px"));
        auto *side = new QComboBox;
        side->addItems({ QObject::tr("Inside"), QObject::tr("Centre"), QObject::tr("Outside") });
        side->setCurrentIndex(1);
        layout->addRow(QObject::tr("Width"), width);
        layout->addRow(QObject::tr("Position"), side);
        layout->addRow(
            new QLabel(QObject::tr("Uses the current colour on a new layer at this frame.")));
        auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
        layout->addRow(buttons);
        QObject::connect(buttons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
        QObject::connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
        if (dlg.exec() == QDialog::Accepted
            && !selops::addOutline(*c.doc, width->value(), selops::Alignment(side->currentIndex())))
            QMessageBox::warning(c.window, dlg.windowTitle(),
                QObject::tr("Choose a visible colour and a selection with a clear edge that fits "
                            "on a bitmap layer."));
    }
}

WP_REGISTER_COMMAND(
    { "selection.quickMask", QT_TRANSLATE_NOOP("wp::Commands", "Quick Mask"), "Selection", 103, "Q",
        [](const AppContext &c) {
            if (!c.tools)
                return;
            if (quickMask(c))
                c.tools->setCurrentTool(c.tools->previousTool() ? c.tools->previousTool()->id()
                                                                : QStringLiteral("brush"));
            else
                c.tools->setCurrentTool(QStringLiteral("selectionpen"));
        },
        { }, quickMask })
WP_REGISTER_COMMAND({ "selection.gamut", QT_TRANSLATE_NOOP("wp::Commands", "Select Colour Gamut"),
    "Selection", 104, { }, [](const AppContext &c) {
        if (c.tools)
            c.tools->setCurrentTool(QStringLiteral("colourgamut"));
    } })
WP_REGISTER_COMMAND(
    { "selection.outline", QT_TRANSLATE_NOOP("wp::Commands", "Outline Selection…"), "Selection",
        203, { }, outline, [](const AppContext &c) { return c.doc && c.doc->hasSelection(); } })
} // namespace wp
