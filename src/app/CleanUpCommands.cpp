// Drawing > Clean Up: Remove Dust, Fill Leftover and Convert Brightness to
// Opacity (roadmap G37, G38). Each runs on the current drawing or on every
// drawing in the cell selection, as one undo step.

#include "app/CommandRegistry.h"
#include "core/Document.h"
#include "tools/inkpaint/CleanUpOps.h"

#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QFutureWatcher>
#include <QLabel>
#include <QMainWindow>
#include <QPushButton>
#include <QSpinBox>
#include <QStatusBar>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrentRun>

#include <functional>
#include <memory>

namespace {

using wp::AppContext;
namespace cu = wp::cleanup;

bool hasBitmapTarget(const AppContext &c)
{
    return c.doc && c.doc->currentLayer() && c.doc->currentLayer()->isDrawingLayer()
        && c.doc->currentDrawing();
}

QComboBox *scopeCombo(QWidget *parent)
{
    auto *box = new QComboBox(parent);
    box->addItem(QObject::tr("Current drawing"));
    box->addItem(QObject::tr("Cell selection range"));
    return box;
}

void report(const AppContext &c, const cu::Report &r)
{
    if (c.window && c.window->statusBar())
        c.window->statusBar()->showMessage(r.message, 4000);
}

// Common dialog frame: a form, the scope box and OK/Cancel.
struct Dialog {
    QDialog dlg;
    QFormLayout *form;
    QComboBox *scope;
    QVBoxLayout *root;
    Dialog(const AppContext &c, const QString &title)
        : dlg(c.window)
    {
        dlg.setWindowTitle(title);
        root = new QVBoxLayout(&dlg);
        form = new QFormLayout;
        root->addLayout(form);
        scope = scopeCombo(&dlg);
        form->addRow(QObject::tr("Apply to"), scope);
    }
    bool run()
    {
        auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
        QObject::connect(buttons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
        QObject::connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
        root->addWidget(buttons);
        return dlg.exec() == QDialog::Accepted;
    }
    wp::fillops::ApplyTo to() const
    {
        return scope->currentIndex() == 1 ? wp::fillops::ApplyTo::CellRange
                                          : wp::fillops::ApplyTo::Current;
    }
};

void removeDustDialog(const AppContext &c)
{
    static int size = 6;
    Dialog d(c, QObject::tr("Remove Dust"));
    auto *spin = new QSpinBox(&d.dlg);
    spin->setRange(1, 10000);
    spin->setValue(size);
    spin->setSuffix(QObject::tr(" px"));
    d.form->addRow(QObject::tr("Remove specks up to"), spin);
    auto *preview = new QLabel(&d.dlg);
    d.form->addRow(QObject::tr("Found"), preview);
    // The count is computed off the UI thread on a copy of the bitmap.
    auto watcher = std::make_shared<QFutureWatcher<int>>();
    QImage bitmap;
    if (const wp::Drawing *dr = c.doc->currentDrawing()) {
        const wp::Uid sub = c.doc->currentSubLayer();
        bitmap = sub ? (dr->subArt.count(sub) ? dr->subArt.at(sub).bitmap.image() : QImage())
                     : dr->layer(c.doc->currentArtLayer()).bitmap.image();
    }
    // `wanted` is the newest size; `counting` the one the running count is for.
    // A change made while a count runs is counted when it finishes.
    auto wanted = std::make_shared<int>(spin->value());
    auto counting = std::make_shared<int>(-1);
    auto start = std::make_shared<std::function<void()>>();
    *start = [watcher, bitmap, preview, wanted, counting]() {
        if (watcher->isRunning())
            return;
        const int v = *wanted;
        *counting = v;
        preview->setText(QObject::tr("counting..."));
        watcher->setFuture(QtConcurrent::run([bitmap, v]() { return cu::countDust(bitmap, v); }));
    };
    QObject::connect(watcher.get(), &QFutureWatcher<int>::finished, &d.dlg,
        [watcher, preview, wanted, counting, start]() {
            if (*counting != *wanted) {
                (*start)();
                return;
            }
            preview->setText(QObject::tr("%n speck(s)", nullptr, watcher->result()));
        });
    auto update = [wanted, start](int v) {
        *wanted = v;
        (*start)();
    };
    QObject::connect(spin, &QSpinBox::valueChanged, &d.dlg, update);
    update(spin->value());
    if (!d.run())
        return;
    size = spin->value();
    const int maxSize = size;
    cu::runOnBitmapsAsync(*c.doc, d.to(), QObject::tr("Remove Dust"),
        [maxSize](QImage &img) { return cu::removeDust(img, maxSize); },
        [c](const cu::Report &r) { report(c, r); });
}

void fillLeftoverDialog(const AppContext &c)
{
    static int area = 64;
    Dialog d(c, QObject::tr("Fill Leftover"));
    auto *spin = new QSpinBox(&d.dlg);
    spin->setRange(1, 100000);
    spin->setValue(area);
    spin->setSuffix(QObject::tr(" px"));
    d.form->addRow(QObject::tr("Fill unpainted areas up to"), spin);
    if (!d.run())
        return;
    area = spin->value();
    const int maxArea = area;
    cu::runOnBitmapsAsync(*c.doc, d.to(), QObject::tr("Fill Leftover"),
        [maxArea](QImage &img) { return cu::fillLeftover(img, maxArea); },
        [c](const cu::Report &r) { report(c, r); });
}

void brightnessDialog(const AppContext &c)
{
    static int threshold = 255;
    static bool keep = false;
    static bool useCurrent = true;
    Dialog d(c, QObject::tr("Convert Brightness to Opacity"));
    auto *spin = new QSpinBox(&d.dlg);
    spin->setRange(1, 255);
    spin->setValue(threshold);
    d.form->addRow(QObject::tr("Threshold (brighter is transparent)"), spin);
    auto *keepBox = new QCheckBox(QObject::tr("Keep the original colours"), &d.dlg);
    keepBox->setChecked(keep);
    d.form->addRow(keepBox);
    auto *currentBox = new QCheckBox(QObject::tr("Use the current colour (else black)"), &d.dlg);
    currentBox->setChecked(useCurrent);
    currentBox->setEnabled(!keep);
    QObject::connect(keepBox, &QCheckBox::toggled, currentBox, [currentBox](bool k) { currentBox->setEnabled(!k); });
    d.form->addRow(currentBox);
    if (!d.run())
        return;
    threshold = spin->value();
    keep = keepBox->isChecked();
    useCurrent = currentBox->isChecked();
    cu::BrightnessOptions o;
    o.threshold = threshold;
    o.keepColour = keep;
    o.colour = useCurrent ? c.doc->scene().palettes.colorOf(c.doc->currentColor()) : QColor(Qt::black);
    cu::runOnBitmapsAsync(*c.doc, d.to(), QObject::tr("Convert Brightness to Opacity"),
        [o](QImage &img) { return cu::brightnessToOpacity(img, o) ? 1 : 0; },
        [c](const cu::Report &r) { report(c, r); });
}

} // namespace

WP_REGISTER_COMMAND({ "drawing.cleanup.removeDust", QT_TRANSLATE_NOOP("wp::Commands", "Remove Dust..."),
    "Drawing/Clean Up", 700, {}, removeDustDialog, hasBitmapTarget })
WP_REGISTER_COMMAND({ "drawing.cleanup.fillLeftover",
    QT_TRANSLATE_NOOP("wp::Commands", "Fill Leftover..."), "Drawing/Clean Up", 701, {},
    fillLeftoverDialog, hasBitmapTarget })
WP_REGISTER_COMMAND({ "drawing.cleanup.brightnessToOpacity",
    QT_TRANSLATE_NOOP("wp::Commands", "Convert Brightness to Opacity..."), "Drawing/Clean Up", 702,
    {}, brightnessDialog, hasBitmapTarget })
