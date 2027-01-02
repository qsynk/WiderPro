// Drawing > Clean Up: scan clean-up commands (roadmap G120, G121, G122) and
// Auto-Colour In-Betweens (G127).

#include "app/CommandRegistry.h"
#include "core/Document.h"
#include "tools/inkpaint/AutoColour.h"
#include "tools/scan/ScanOps.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QFutureWatcher>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QMainWindow>
#include <QMessageBox>
#include <QPainter>
#include <QPushButton>
#include <QSpinBox>
#include <QStatusBar>
#include <QTimer>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrentRun>

#include <memory>

namespace {

using wp::AppContext;
namespace sc = wp::scan;
using wp::fillops::ApplyTo;

bool hasBitmapTarget(const AppContext &c)
{
    return c.doc && c.doc->currentLayer() && c.doc->currentLayer()->isDrawingLayer()
        && c.doc->currentDrawing();
}

bool hasDrawingLayer(const AppContext &c)
{
    return c.doc && c.doc->currentLayer() && c.doc->currentLayer()->isDrawingLayer();
}

void say(const AppContext &c, const QString &text)
{
    if (c.window && c.window->statusBar())
        c.window->statusBar()->showMessage(text, 6000);
}

struct Frame {
    QDialog dlg;
    QVBoxLayout *root;
    QFormLayout *form;
    QComboBox *scope;
    Frame(const AppContext &c, const QString &title)
        : dlg(c.window)
    {
        dlg.setWindowTitle(title);
        root = new QVBoxLayout(&dlg);
        form = new QFormLayout;
        root->addLayout(form);
        scope = new QComboBox(&dlg);
        scope->addItem(QObject::tr("Current drawing"), int(ApplyTo::Current));
        scope->addItem(QObject::tr("Cell selection range"), int(ApplyTo::CellRange));
        scope->addItem(QObject::tr("All drawings of the layer"), int(ApplyTo::AllDrawings));
        form->addRow(QObject::tr("Apply to"), scope);
    }
    bool run()
    {
        auto *b = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
        QObject::connect(b, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
        QObject::connect(b, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
        root->addWidget(b);
        return dlg.exec() == QDialog::Accepted;
    }
    ApplyTo to() const { return ApplyTo(scope->currentData().toInt()); }
};

QSpinBox *spin(QWidget *parent, int lo, int hi, int value, const QString &suffix = {})
{
    auto *s = new QSpinBox(parent);
    s->setRange(lo, hi);
    s->setValue(value);
    s->setSuffix(suffix);
    return s;
}

// The current bitmap, scaled down so its longest side is at most `maxSide`.
QImage currentBitmap(const AppContext &c, double *scale)
{
    *scale = 1.0;
    const wp::Drawing *d = c.doc->currentDrawing();
    if (!d)
        return {};
    const wp::Uid sub = c.doc->currentSubLayer();
    QImage img = sub ? (d->subArt.count(sub) ? d->subArt.at(sub).bitmap.image() : QImage())
                     : d->layer(c.doc->currentArtLayer()).bitmap.image();
    return img;
}

QImage downscaled(const QImage &img, int maxSide, double *factor)
{
    *factor = 1.0;
    if (img.isNull())
        return img;
    const int longest = std::max(img.width(), img.height());
    if (longest <= maxSide)
        return img;
    *factor = double(maxSide) / longest;
    return img.scaled(
        std::max(1, int(img.width() * *factor)), std::max(1, int(img.height() * *factor)),
        Qt::KeepAspectRatio, Qt::SmoothTransformation);
}

// ---- Peg holes ---------------------------------------------------------------

void pegDialog(const AppContext &c)
{
    static sc::PegOptions saved;
    Frame f(c, QObject::tr("Align Peg Holes"));
    QDialog *dlg = &f.dlg;
    auto *layout = new QComboBox(dlg);
    layout->addItem(QObject::tr("3 holes"), int(sc::PegLayout::ThreeHole));
    layout->addItem(QObject::tr("2 holes"), int(sc::PegLayout::TwoHole));
    layout->setCurrentIndex(saved.layout == sc::PegLayout::TwoHole ? 1 : 0);
    auto *shape = new QComboBox(dlg);
    shape->addItem(QObject::tr("Round"), int(sc::PegShape::Round));
    shape->addItem(QObject::tr("Acme (slot)"), int(sc::PegShape::Acme));
    shape->setCurrentIndex(saved.shape == sc::PegShape::Acme ? 1 : 0);
    auto *edge = new QComboBox(dlg);
    edge->addItem(QObject::tr("Top"), int(sc::PegEdge::Top));
    edge->addItem(QObject::tr("Bottom"), int(sc::PegEdge::Bottom));
    edge->setCurrentIndex(saved.edge == sc::PegEdge::Bottom ? 1 : 0);
    auto *look = new QComboBox(dlg);
    look->addItem(QObject::tr("Dark"), int(sc::HoleLook::Dark));
    look->addItem(QObject::tr("Transparent"), int(sc::HoleLook::Transparent));
    look->addItem(QObject::tr("Light"), int(sc::HoleLook::Light));
    look->setCurrentIndex(int(saved.look));
    auto *minSize = spin(dlg, 3, 2000, saved.minSize, QObject::tr(" px"));
    auto *maxSize = spin(dlg, 4, 4000, saved.maxSize, QObject::tr(" px"));
    f.form->addRow(QObject::tr("Layout"), layout);
    f.form->addRow(QObject::tr("Hole shape"), shape);
    f.form->addRow(QObject::tr("Paper edge"), edge);
    f.form->addRow(QObject::tr("Holes look"), look);
    f.form->addRow(QObject::tr("Smallest hole"), minSize);
    f.form->addRow(QObject::tr("Largest hole"), maxSize);
    auto *useCurrent = new QCheckBox(QObject::tr("Use this drawing's holes as the reference"), dlg);
    useCurrent->setChecked(true);
    f.form->addRow(useCurrent);
    auto *refX = spin(dlg, -20000, 20000, 0);
    auto *refY = spin(dlg, -20000, 20000, -c.doc->scene().height / 2 + 60);
    refX->setEnabled(false);
    refY->setEnabled(false);
    QObject::connect(useCurrent, &QCheckBox::toggled, dlg, [=](bool on) {
        refX->setEnabled(!on);
        refY->setEnabled(!on);
    });
    f.form->addRow(QObject::tr("Reference X"), refX);
    f.form->addRow(QObject::tr("Reference Y"), refY);
    auto *preview = new QLabel(dlg);
    preview->setMinimumSize(360, 200);
    preview->setAlignment(Qt::AlignCenter);
    f.root->insertWidget(1, preview);

    auto options = [=]() {
        sc::PegOptions o;
        o.layout = sc::PegLayout(layout->currentData().toInt());
        o.shape = sc::PegShape(shape->currentData().toInt());
        o.edge = sc::PegEdge(edge->currentData().toInt());
        o.look = sc::HoleLook(look->currentData().toInt());
        o.minSize = minSize->value();
        o.maxSize = std::max(maxSize->value(), minSize->value() + 1);
        return o;
    };
    double scale = 1.0;
    const QImage full = currentBitmap(c, &scale);
    double factor = 1.0;
    const QImage small = downscaled(full, 900, &factor);
    auto refresh = [=]() {
        if (small.isNull()) {
            preview->setText(QObject::tr("The current drawing has no bitmap."));
            return;
        }
        sc::PegOptions o = options();
        o.minSize = std::max(2, int(o.minSize * factor));
        o.maxSize = std::max(o.minSize + 1, int(o.maxSize * factor));
        const sc::PegDetection d = sc::detectPegHoles(small, o);
        const QImage img = sc::pegPreview(small, o, d);
        preview->setPixmap(QPixmap::fromImage(img.scaled(
            preview->size().expandedTo(QSize(360, 200)), Qt::KeepAspectRatio, Qt::SmoothTransformation)));
    };
    for (QComboBox *b : { layout, shape, edge, look })
        QObject::connect(b, &QComboBox::currentIndexChanged, dlg, refresh);
    QObject::connect(minSize, &QSpinBox::valueChanged, dlg, refresh);
    QObject::connect(maxSize, &QSpinBox::valueChanged, dlg, refresh);
    refresh();
    if (!f.run())
        return;
    saved = options();
    sc::PegAlignOptions a;
    a.peg = saved;
    if (useCurrent->isChecked()) {
        const auto centre = sc::currentCentreLocal(*c.doc, a.peg);
        if (!centre) {
            QMessageBox::warning(c.window, QObject::tr("Align Peg Holes"),
                QObject::tr("No peg holes were found in the current drawing, so there is no reference."));
            return;
        }
        a.reference = *centre;
    } else {
        a.reference = QPointF(refX->value(), refY->value());
    }
    if (!sc::alignPegHolesAsync(*c.doc, f.to(), a, [c](const sc::ScanReport &r) { say(c, r.message); }))
        say(c, QObject::tr("The background queue is full."));
}

// ---- Clean up scan -------------------------------------------------------------

void cleanDialog(const AppContext &c)
{
    static sc::CleanOptions saved;
    Frame f(c, QObject::tr("Clean Up Scan"));
    QDialog *dlg = &f.dlg;
    auto *removePaper = new QCheckBox(QObject::tr("Remove the paper (white becomes transparent)"), dlg);
    removePaper->setChecked(saved.removePaper);
    auto *white = spin(dlg, 1, 255, saved.whitePoint);
    auto *black = spin(dlg, 0, 254, saved.blackPoint);
    auto *dark = spin(dlg, -100, 100, saved.darkness);
    auto *sharp = spin(dlg, 0, 500, saved.sharpen, QObject::tr(" %"));
    auto *radius = spin(dlg, 1, 20, saved.sharpenRadius, QObject::tr(" px"));
    auto *speck = spin(dlg, 0, 10000, saved.despeckle, QObject::tr(" px"));
    auto *bin = new QCheckBox(QObject::tr("Binarise (keep the anti-aliasing)"), dlg);
    bin->setChecked(saved.binarise);
    auto *thr = spin(dlg, 1, 255, saved.threshold);
    auto *soft = spin(dlg, 0, 127, saved.softness);
    auto *keep = new QCheckBox(QObject::tr("Keep the scan's colours (else black lines)"), dlg);
    keep->setChecked(saved.keepColour);
    auto *toLine = new QCheckBox(QObject::tr("Output to the Line art layer"), dlg);
    toLine->setChecked(saved.toLineArt);
    f.form->addRow(removePaper);
    f.form->addRow(QObject::tr("White point"), white);
    f.form->addRow(QObject::tr("Black point"), black);
    f.form->addRow(QObject::tr("Line darkness"), dark);
    f.form->addRow(QObject::tr("Sharpen"), sharp);
    f.form->addRow(QObject::tr("Sharpen radius"), radius);
    f.form->addRow(QObject::tr("Remove specks up to"), speck);
    f.form->addRow(bin);
    f.form->addRow(QObject::tr("Threshold"), thr);
    f.form->addRow(QObject::tr("Edge softness"), soft);
    f.form->addRow(keep);
    f.form->addRow(toLine);

    auto options = [=]() {
        sc::CleanOptions o;
        o.removePaper = removePaper->isChecked();
        o.whitePoint = white->value();
        o.blackPoint = std::min(black->value(), white->value() - 1);
        o.darkness = dark->value();
        o.sharpen = sharp->value();
        o.sharpenRadius = radius->value();
        o.despeckle = speck->value();
        o.binarise = bin->isChecked();
        o.threshold = thr->value();
        o.softness = soft->value();
        o.keepColour = keep->isChecked();
        o.toLineArt = toLine->isChecked();
        return o;
    };
    auto apply = [=](const sc::CleanOptions &o) {
        removePaper->setChecked(o.removePaper);
        white->setValue(o.whitePoint);
        black->setValue(o.blackPoint);
        dark->setValue(o.darkness);
        sharp->setValue(o.sharpen);
        radius->setValue(o.sharpenRadius);
        speck->setValue(o.despeckle);
        bin->setChecked(o.binarise);
        thr->setValue(o.threshold);
        soft->setValue(o.softness);
        keep->setChecked(o.keepColour);
        toLine->setChecked(o.toLineArt);
    };

    // Presets.
    auto *presets = new QComboBox(dlg);
    auto *savePreset = new QPushButton(QObject::tr("Save..."), dlg);
    auto *delPreset = new QPushButton(QObject::tr("Delete"), dlg);
    auto fillPresets = [presets]() {
        presets->clear();
        presets->addItem(QObject::tr("(Presets)"));
        presets->addItems(sc::cleanPresetNames());
    };
    fillPresets();
    auto *presetRow = new QHBoxLayout;
    presetRow->addWidget(presets, 1);
    presetRow->addWidget(savePreset);
    presetRow->addWidget(delPreset);
    f.form->insertRow(0, QObject::tr("Preset"), presetRow);
    QObject::connect(presets, &QComboBox::activated, dlg, [=](int i) {
        if (i <= 0)
            return;
        if (const auto o = sc::loadCleanPreset(presets->itemText(i)))
            apply(*o);
    });
    QObject::connect(savePreset, &QPushButton::clicked, dlg, [=]() {
        bool ok = false;
        const QString name = QInputDialog::getText(dlg, QObject::tr("Save Preset"),
            QObject::tr("Preset name"), QLineEdit::Normal, QString(), &ok);
        if (ok && sc::saveCleanPreset(name, options())) {
            fillPresets();
            presets->setCurrentText(name.trimmed());
        }
    });
    QObject::connect(delPreset, &QPushButton::clicked, dlg, [=]() {
        if (presets->currentIndex() > 0) {
            sc::deleteCleanPreset(presets->currentText());
            fillPresets();
        }
    });

    // Live preview of a reduced copy, computed off the UI thread.
    auto *preview = new QLabel(dlg);
    preview->setMinimumSize(360, 240);
    preview->setAlignment(Qt::AlignCenter);
    preview->setAutoFillBackground(true);
    f.root->insertWidget(1, preview);
    double scale = 1.0, factor = 1.0;
    const QImage small = downscaled(currentBitmap(c, &scale), 640, &factor);
    auto watcher = std::make_shared<QFutureWatcher<QImage>>();
    auto dirty = std::make_shared<bool>(false);
    auto start = std::make_shared<std::function<void()>>();
    *start = [=]() {
        if (small.isNull() || watcher->isRunning()) {
            if (watcher->isRunning())
                *dirty = true;
            return;
        }
        *dirty = false;
        sc::CleanOptions o = options();
        o.sharpenRadius = std::max(1, int(std::lround(o.sharpenRadius * factor)));
        o.despeckle = int(std::lround(o.despeckle * factor * factor));
        watcher->setFuture(QtConcurrent::run([small, o]() { return sc::cleanScan(small, o); }));
    };
    QObject::connect(watcher.get(), &QFutureWatcher<QImage>::finished, dlg, [=]() {
        QImage out = watcher->result();
        if (!out.isNull()) {
            QImage bg(out.size(), QImage::Format_ARGB32_Premultiplied);
            bg.fill(QColor(120, 160, 120)); // Transparent areas show as green
            QPainter p(&bg);
            p.drawImage(0, 0, out);
            p.end();
            preview->setPixmap(QPixmap::fromImage(bg));
        }
        if (*dirty)
            (*start)();
    });
    auto *debounce = new QTimer(dlg);
    debounce->setSingleShot(true);
    debounce->setInterval(120);
    QObject::connect(debounce, &QTimer::timeout, dlg, [=]() { (*start)(); });
    for (QSpinBox *s : { white, black, dark, sharp, radius, speck, thr, soft })
        QObject::connect(s, &QSpinBox::valueChanged, debounce, qOverload<>(&QTimer::start));
    for (QCheckBox *b : { removePaper, bin, keep, toLine })
        QObject::connect(b, &QCheckBox::toggled, debounce, qOverload<>(&QTimer::start));
    if (small.isNull())
        preview->setText(QObject::tr("The current drawing has no bitmap."));
    else
        (*start)();

    if (!f.run()) {
        watcher->waitForFinished();
        return;
    }
    watcher->waitForFinished();
    saved = options();
    if (!sc::cleanScansAsync(*c.doc, f.to(), saved, [c](const sc::ScanReport &r) { say(c, r.message); }))
        say(c, QObject::tr("The background queue is full."));
}

// ---- Colour line separation --------------------------------------------------

void separateDialog(const AppContext &c)
{
    static sc::SeparateOptions saved;
    Frame f(c, QObject::tr("Separate Colour Lines"));
    QDialog *dlg = &f.dlg;
    struct Row {
        QCheckBox *on;
        QSpinBox *hue;
        QSpinBox *tol;
    };
    auto addRule = [&](const QString &name, const sc::HueRule &r) {
        Row row;
        row.on = new QCheckBox(name, dlg);
        row.on->setChecked(r.enabled);
        row.hue = spin(dlg, 0, 359, r.hue, QString::fromUtf8("\xC2\xB0"));
        row.tol = spin(dlg, 1, 180, r.tolerance, QString::fromUtf8("\xC2\xB0"));
        auto *h = new QHBoxLayout;
        h->addWidget(row.hue);
        h->addWidget(new QLabel(QObject::tr("\xC2\xB1"), dlg));
        h->addWidget(row.tol);
        f.form->addRow(row.on, h);
        return row;
    };
    const Row red = addRule(QObject::tr("Red lines"), saved.red);
    const Row blue = addRule(QObject::tr("Blue lines"), saved.blue);
    const Row green = addRule(QObject::tr("Green lines"), saved.green);
    auto *sat = spin(dlg, 0, 255, saved.minSaturation);
    auto *white = spin(dlg, 1, 255, saved.whitePoint);
    auto *other = new QCheckBox(QObject::tr("Other colours go to the line art as grey"), dlg);
    other->setChecked(saved.keepOther);
    f.form->addRow(QObject::tr("Minimum saturation for coloured lines"), sat);
    f.form->addRow(QObject::tr("White point (paper)"), white);
    f.form->addRow(other);
    if (!f.run())
        return;
    auto rule = [](const Row &r) {
        return sc::HueRule { r.on->isChecked(), r.hue->value(), r.tol->value() };
    };
    saved.red = rule(red);
    saved.blue = rule(blue);
    saved.green = rule(green);
    saved.minSaturation = sat->value();
    saved.whitePoint = white->value();
    saved.keepOther = other->isChecked();
    if (!sc::separateColourLinesAsync(
            *c.doc, f.to(), saved, [c](const sc::ScanReport &r) { say(c, r.message); }))
        say(c, QObject::tr("The background queue is full."));
}

// ---- Auto-colour -----------------------------------------------------------------

void autoColourCommand(const AppContext &c)
{
    Frame f(c, QObject::tr("Auto-Colour In-Betweens"));
    QDialog *dlg = &f.dlg;
    f.form->addRow(new QLabel(QObject::tr("Paints the unfilled closed regions of in-between drawings "
                                          "with the colours of the nearest key drawings."),
        dlg));
    if (!f.run())
        return;
    if (!wp::autocolour::autoColourAsync(*c.doc, f.to(), [c](const wp::autocolour::Report &r) {
            QString text = r.message;
            if (r.left > 0 && !r.notes.isEmpty())
                text += QStringLiteral(" ") + r.notes.join(QStringLiteral(" | "));
            say(c, text);
        }))
        say(c, QObject::tr("The background queue is full."));
}

} // namespace

WP_REGISTER_COMMAND({ "drawing.cleanup.pegAlign", QT_TRANSLATE_NOOP("wp::Commands", "Align Peg Holes..."),
    "Drawing/Clean Up", 710, {}, pegDialog, hasBitmapTarget })
WP_REGISTER_COMMAND({ "drawing.cleanup.scan", QT_TRANSLATE_NOOP("wp::Commands", "Clean Up Scan..."),
    "Drawing/Clean Up", 711, {}, cleanDialog, hasBitmapTarget })
WP_REGISTER_COMMAND({ "drawing.cleanup.separateLines",
    QT_TRANSLATE_NOOP("wp::Commands", "Separate Colour Lines..."), "Drawing/Clean Up", 712, {},
    separateDialog, hasBitmapTarget })
WP_REGISTER_COMMAND({ "drawing.autoColourInbetweens",
    QT_TRANSLATE_NOOP("wp::Commands", "Auto-Colour In-Betweens..."), "Drawing/Clean Up", 720, {},
    autoColourCommand, hasDrawingLayer })
