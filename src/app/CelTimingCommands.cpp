#include "app/CommandRegistry.h"
#include "core/CelTiming.h"

#include <QCheckBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QInputDialog>
#include <QLabel>
#include <QMainWindow>
#include <QMessageBox>
#include <QPushButton>
#include <QSpinBox>

#include <algorithm>
#include <cmath>

namespace wp {
namespace {
    void report(const AppContext &c, const QString &error)
    {
        if (!error.isEmpty())
            QMessageBox::warning(c.window, QObject::tr("Timeline"), error);
    }

    void retimeDialog(const AppContext &c)
    {
        const auto &s = c.doc->scene();
        QDialog dialog(c.window);
        dialog.setWindowTitle(QObject::tr("Retime Timeline"));
        auto *form = new QFormLayout(&dialog);
        auto *fps = new QDoubleSpinBox;
        fps->setRange(1, 120);
        fps->setDecimals(3);
        fps->setValue(s.fps);
        auto *frames = new QSpinBox;
        frames->setRange(1, 100000);
        frames->setValue(s.frameCount);
        auto *duration = new QCheckBox(QObject::tr("Keep duration when changing frame rate"));
        auto *info = new QLabel;
        info->setWordWrap(true);
        form->addRow(QObject::tr("Frame rate"), fps);
        form->addRow(QObject::tr("Total frames"), frames);
        form->addRow(duration);
        form->addRow(info);
        auto *warning = new QLabel(
            QObject::tr("Retimes all layers, including locked layers, camera keys and timesheet "
                        "notes in this timeline. Shortening can drop exposures or combine keys."));
        warning->setWordWrap(true);
        form->addRow(warning);
        auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
        form->addRow(buttons);
        QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
        QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
        const double seconds = s.frameCount / s.fps;
        auto refresh = [=] {
            frames->setEnabled(!duration->isChecked());
            if (duration->isChecked())
                frames->setValue(std::max(1, qRound(seconds * fps->value())));
            const bool fits
                = !duration->isChecked() || std::round(seconds * fps->value()) <= 100000;
            info->setText(fits ? QObject::tr("Duration %1 s → %2 s")
                                     .arg(seconds, 0, 'f', 3)
                                     .arg(frames->value() / fps->value(), 0, 'f', 3)
                               : QObject::tr("This frame rate would exceed 100,000 frames."));
            buttons->button(QDialogButtonBox::Ok)->setEnabled(fits);
        };
        QObject::connect(fps, &QDoubleSpinBox::valueChanged, &dialog, refresh);
        QObject::connect(frames, &QSpinBox::valueChanged, &dialog, refresh);
        QObject::connect(duration, &QCheckBox::toggled, &dialog, refresh);
        refresh();
        if (dialog.exec() == QDialog::Accepted)
            report(c, timing::retime(*c.doc, frames->value(), fps->value()));
    }

    void stretchDialog(const AppContext &c)
    {
        const auto cells = c.doc->effectiveCellSelection();
        if (cells.isEmpty())
            return;
        bool ok = false;
        const int count = QInputDialog::getInt(c.window, QObject::tr("Stretch Cells"),
            QObject::tr("New length of frames %1–%2 on unlocked drawing layers. Later cells shift. "
                        "Shortening can drop exposures.")
                .arg(cells.from + 1)
                .arg(cells.to + 1),
            cells.to - cells.from + 1, 1, 100000 - cells.from, 1, &ok);
        if (ok)
            report(c, timing::stretch(*c.doc, cells, count));
    }

    bool canSplit(const AppContext &c)
    {
        const int f = c.doc->currentFrame();
        for (Uid uid : c.doc->effectiveCellSelection().layers) {
            const auto *l = c.doc->scene().findLayer(uid);
            if (l && l->isDrawingLayer() && !l->isEffectivelyLocked() && !l->selectionStore
                && l->fileSource.isEmpty() && f > 0 && !l->exposure.value(f).isEmpty()
                && l->exposure.value(f) == l->exposure.value(f - 1))
                return true;
        }
        return false;
    }
}

WP_REGISTER_COMMAND(
    { "timeline.splitHold", QT_TRANSLATE_NOOP("wp::Commands", "Split Hold at Playhead"), "Timeline",
        121, { }, [](const AppContext &c) { timing::splitHolds(*c.doc, false); }, canSplit })
WP_REGISTER_COMMAND(
    { "timeline.splitMidpoints", QT_TRANSLATE_NOOP("wp::Commands", "Split Holds at Midpoints"),
        "Timeline", 122, { }, [](const AppContext &c) { timing::splitHolds(*c.doc, true); } })
WP_REGISTER_COMMAND({ "timeline.extendOnDraw",
    QT_TRANSLATE_NOOP("wp::Commands", "Extend Previous Cel When Drawing"), "Timeline", 123, { },
    [](const AppContext &) { timing::setExtendOnDraw(!timing::extendOnDraw()); }, { },
    [](const AppContext &) { return timing::extendOnDraw(); } })
WP_REGISTER_COMMAND({ "timeline.stretch", QT_TRANSLATE_NOOP("wp::Commands", "Stretch Cells…"),
    "Timeline", 124, { }, stretchDialog })
WP_REGISTER_COMMAND({ "timeline.retime", QT_TRANSLATE_NOOP("wp::Commands", "Retime Timeline…"),
    "Timeline", 125, { }, retimeDialog })
} // namespace wp
