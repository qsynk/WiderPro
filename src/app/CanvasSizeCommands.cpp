#include "app/CommandRegistry.h"
#include "app/PlaybackController.h"
#include "core/CanvasSize.h"

#include <QButtonGroup>
#include <QDialog>
#include <QDialogButtonBox>
#include <QElapsedTimer>
#include <QFormLayout>
#include <QGridLayout>
#include <QLabel>
#include <QMainWindow>
#include <QMessageBox>
#include <QProgressDialog>
#include <QSpinBox>
#include <QToolButton>

namespace wp {
namespace {
    void report(QWidget *parent, const QString &error)
    {
        if (!error.isEmpty())
            QMessageBox::warning(parent, QObject::tr("Canvas"), error);
    }

    void dimensions(const AppContext &ctx, bool resample)
    {
        if (!ctx.doc)
            return;
        if (ctx.playback)
            ctx.playback->stop();
        auto &doc = *ctx.doc;
        const QSize size(doc.scene().width, doc.scene().height);
        QDialog dlg(ctx.window);
        dlg.setWindowTitle(
            resample ? QObject::tr("Change Image Resolution") : QObject::tr("Change Canvas Size"));
        auto *form = new QFormLayout(&dlg);
        form->addRow(new QLabel(
            QObject::tr("Current size    %1 × %2 px").arg(size.width()).arg(size.height())));
        auto dimension = [&](const QString &label, int value) {
            auto *spin = new QSpinBox;
            spin->setRange(16, 16384);
            spin->setSuffix(QObject::tr(" px"));
            spin->setValue(value);
            form->addRow(label, spin);
            return spin;
        };
        auto *width = dimension(QObject::tr("Width"), size.width());
        auto *height = dimension(QObject::tr("Height"), size.height());
        QButtonGroup anchors(&dlg);
        if (resample) {
            height->setReadOnly(true);
            height->setButtonSymbols(QAbstractSpinBox::NoButtons);
            const double ratio = double(size.height()) / size.width();
            height->setRange(0, 16777216);
            QObject::connect(width, &QSpinBox::valueChanged, height,
                [height, ratio](int w) { height->setValue(qRound(ratio * w)); });
        } else {
            auto *grid = new QGridLayout;
            grid->setSpacing(3);
            const QStringList names { QObject::tr("Top left"), QObject::tr("Top"),
                QObject::tr("Top right"), QObject::tr("Left"), QObject::tr("Centre"),
                QObject::tr("Right"), QObject::tr("Bottom left"), QObject::tr("Bottom"),
                QObject::tr("Bottom right") };
            const QString marks = QStringLiteral("↖↑↗←●→↙↓↘");
            for (int i = 0; i < 9; ++i) {
                auto *b = new QToolButton;
                b->setCheckable(true);
                b->setText(marks.mid(i, 1));
                b->setToolTip(names[i]);
                b->setAccessibleName(names[i]);
                b->setFixedSize(34, 30);
                anchors.addButton(b, i);
                grid->addWidget(b, i / 3, i % 3);
                b->setChecked(i == 4);
            }
            grid->setColumnStretch(3, 1);
            form->addRow(QObject::tr("Anchor"), grid);
        }
        auto *hint = new QLabel(resample
                ? QObject::tr("Scales the active timeline proportionally, including hidden and "
                              "locked artwork.")
                : QObject::tr(
                      "The anchor stays fixed. Artwork outside the canvas remains editable."));
        hint->setWordWrap(true);
        hint->setMinimumWidth(290);
        form->addRow(hint);
        auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
        form->addRow(buttons);
        QObject::connect(buttons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
        QObject::connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
        if (dlg.exec() != QDialog::Accepted)
            return;
        const int i = anchors.checkedId();
        if (!resample) {
            report(ctx.window,
                canvasSize::resize(
                    doc, { width->value(), height->value() }, { (i % 3) * .5, (i / 3) * .5 }));
            return;
        }
        QProgressDialog progress(
            QObject::tr("Resampling artwork…"), QObject::tr("Cancel"), 0, 1, ctx.window);
        progress.setWindowModality(Qt::WindowModal);
        progress.setMinimumDuration(300);
        QElapsedTimer tick;
        tick.start();
        const auto error = canvasSize::resample(doc, width->value(), [&](int done, int total) {
            if (done == 0)
                progress.setMaximum(total + 1);
            if (done == 0 || done == total || tick.elapsed() >= 40) {
                progress.setValue(done);
                tick.restart();
            }
            return !progress.wasCanceled();
        });
        progress.close();
        report(ctx.window, error);
    }
} // namespace

WP_REGISTER_COMMAND(
    { "scene.resolution", QT_TRANSLATE_NOOP("wp::Commands", "Change Image Resolution…"), "Scene",
        111, { }, [](const AppContext &c) { dimensions(c, true); } })
WP_REGISTER_COMMAND({ "scene.canvasSize", QT_TRANSLATE_NOOP("wp::Commands", "Change Canvas Size…"),
    "Scene", 112, { }, [](const AppContext &c) { dimensions(c, false); } })
WP_REGISTER_COMMAND({ "scene.cropToSelection",
    QT_TRANSLATE_NOOP("wp::Commands", "Crop to Selection"), "Scene", 113, { },
    [](const AppContext &c) {
        if (c.playback)
            c.playback->stop();
        if (c.doc)
            report(c.window, canvasSize::crop(*c.doc));
    },
    [](const AppContext &c) {
        return c.doc && c.doc->hasSelection() && !c.doc->selection().outsideSelected;
    } })
} // namespace wp
