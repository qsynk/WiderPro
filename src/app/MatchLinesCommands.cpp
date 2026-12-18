// Layer > Corrections > Match Lines (roadmap G142): merges a correction line
// pass into target animation cels.

#include "app/CommandRegistry.h"
#include "app/MatchLinesOps.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QMainWindow>
#include <QMessageBox>
#include <QStatusBar>
#include <QVBoxLayout>

namespace {

using wp::AppContext;
namespace ml = wp::matchlines;

bool canMatchLines(const AppContext &c)
{
    return c.doc && c.doc->scene().drawingLayers().size() >= 2;
}

QString layerLabel(const wp::Layer *l)
{
    if (!l)
        return {};
    if (l->correction)
        return QStringLiteral("%1 (%2)").arg(l->name, l->correction->roleLabel());
    return l->name;
}

void runMatchLinesDialog(const AppContext &c)
{
    if (!c.doc)
        return;

    static ml::Options saved;
    QDialog dlg(c.window);
    dlg.setWindowTitle(QObject::tr("Match Lines (Merge Correction into Cel)"));
    auto *root = new QVBoxLayout(&dlg);
    auto *form = new QFormLayout;
    root->addLayout(form);

    const QVector<wp::Layer *> layers = c.doc->scene().layersInOrder();
    auto *srcCombo = new QComboBox(&dlg);
    auto *dstCombo = new QComboBox(&dlg);
    for (const wp::Layer *l : layers) {
        if (!l || !l->isDrawingLayer() || l->selectionStore)
            continue;
        srcCombo->addItem(layerLabel(l), QVariant::fromValue(quint64(l->uid)));
        if (!l->isEffectivelyLocked() && l->isEffectivelyVisible() && l->fileSource.isEmpty())
            dstCombo->addItem(layerLabel(l), QVariant::fromValue(quint64(l->uid)));
    }
    if (srcCombo->count() < 2 || dstCombo->count() == 0) {
        QMessageBox::information(c.window, QObject::tr("Match Lines"),
            QObject::tr("Need at least one source drawing layer and one unlocked, visible target "
                        "drawing layer."));
        return;
    }

    const wp::Uid defSrc = ml::defaultSourceLayer(*c.doc);
    const wp::Uid defDst = ml::defaultTargetLayer(*c.doc, defSrc);
    if (const int i = srcCombo->findData(QVariant::fromValue(quint64(defSrc))); i >= 0)
        srcCombo->setCurrentIndex(i);
    if (const int i = dstCombo->findData(QVariant::fromValue(quint64(defDst))); i >= 0)
        dstCombo->setCurrentIndex(i);

    auto *artCombo = new QComboBox(&dlg);
    artCombo->addItem(QObject::tr("Line Art"), int(wp::ArtLayer::Line));
    artCombo->addItem(QObject::tr("Colour Art"), int(wp::ArtLayer::Colour));
    artCombo->addItem(QObject::tr("Overlay Art"), int(wp::ArtLayer::Overlay));
    artCombo->addItem(QObject::tr("Underlay Art"), int(wp::ArtLayer::Underlay));
    if (const int i = artCombo->findData(int(saved.targetArtLayer)); i >= 0)
        artCombo->setCurrentIndex(i);

    auto *scopeCombo = new QComboBox(&dlg);
    scopeCombo->addItem(QObject::tr("Current frame"), int(ml::Scope::CurrentFrame));
    scopeCombo->addItem(QObject::tr("Selected cells"), int(ml::Scope::CellSelection));
    scopeCombo->addItem(QObject::tr("All frames"), int(ml::Scope::AllFrames));
    scopeCombo->setCurrentIndex(int(saved.scope));

    auto *placeCombo = new QComboBox(&dlg);
    placeCombo->addItem(QObject::tr("Above target lines"), int(ml::Placement::Above));
    placeCombo->addItem(QObject::tr("Below target lines"), int(ml::Placement::Below));
    placeCombo->setCurrentIndex(int(saved.placement));

    auto *colourCombo = new QComboBox(&dlg);
    colourCombo->addItem(QObject::tr("Keep source colour"), int(ml::ColourMode::KeepSource));
    colourCombo->addItem(
        QObject::tr("Use correction layer tint"), int(ml::ColourMode::CorrectionTint));
    colourCombo->addItem(QObject::tr("Use current palette swatch"), int(ml::ColourMode::CurrentColour));
    colourCombo->setCurrentIndex(int(saved.colourMode));

    auto *includeFills = new QCheckBox(QObject::tr("Also merge vector fills"), &dlg);
    includeFills->setChecked(saved.includeFills);
    auto *splitHolds = new QCheckBox(
        QObject::tr("Split held target cels when corrections vary across frames"), &dlg);
    splitHolds->setChecked(saved.splitHeldCels);
    auto *hideSource = new QCheckBox(QObject::tr("Hide source correction layer afterwards"), &dlg);
    hideSource->setChecked(saved.hideSourceLayer);

    form->addRow(QObject::tr("Correction layer"), srcCombo);
    form->addRow(QObject::tr("Target cel layer"), dstCombo);
    form->addRow(QObject::tr("Destination art"), artCombo);
    form->addRow(QObject::tr("Frames"), scopeCombo);
    form->addRow(QObject::tr("Placement"), placeCombo);
    form->addRow(QObject::tr("Line colour"), colourCombo);
    form->addRow(includeFills);
    form->addRow(splitHolds);
    form->addRow(hideSource);

    auto *note = new QLabel(&dlg);
    note->setWordWrap(true);
    root->addWidget(note);

    auto updateNote = [&]() {
        const wp::Uid sUid = srcCombo->currentData().toULongLong();
        const wp::Uid dUid = dstCombo->currentData().toULongLong();
        if (sUid == dUid) {
            note->setText(QObject::tr("Choose two different layers."));
            return;
        }
        const auto sc = ml::Scope(scopeCombo->currentData().toInt());
        const QVector<int> fs = ml::scopeFrames(*c.doc, sc);
        note->setText(
            QObject::tr("Checks %n frame(s); transforms and selection masks are applied cleanly.",
                nullptr, int(fs.size())));
    };
    QObject::connect(srcCombo, &QComboBox::currentIndexChanged, &dlg, updateNote);
    QObject::connect(dstCombo, &QComboBox::currentIndexChanged, &dlg, updateNote);
    QObject::connect(scopeCombo, &QComboBox::currentIndexChanged, &dlg, updateNote);
    updateNote();

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    root->addWidget(buttons);

    if (dlg.exec() != QDialog::Accepted)
        return;

    ml::Options opts;
    opts.sourceLayer = srcCombo->currentData().toULongLong();
    opts.targetLayer = dstCombo->currentData().toULongLong();
    opts.targetArtLayer = wp::ArtLayer(artCombo->currentData().toInt());
    opts.scope = ml::Scope(scopeCombo->currentData().toInt());
    opts.placement = ml::Placement(placeCombo->currentData().toInt());
    opts.colourMode = ml::ColourMode(colourCombo->currentData().toInt());
    opts.includeFills = includeFills->isChecked();
    opts.splitHeldCels = splitHolds->isChecked();
    opts.hideSourceLayer = hideSource->isChecked();
    saved = opts;

    const ml::Result res = ml::mergeCorrectionLines(*c.doc, opts);
    if (!res.applied) {
        if (c.window)
            QMessageBox::information(c.window, QObject::tr("Match Lines"), res.error);
        return;
    }
    if (c.window && c.window->statusBar())
        c.window->statusBar()->showMessage(res.message, 5000);
}

} // namespace

WP_REGISTER_COMMAND({ "layer.matchLines",
    QT_TRANSLATE_NOOP("wp::Commands", "Match Lines (Merge Correction into Cel)..."),
    "Layer/Corrections", 655, {}, runMatchLinesDialog, canMatchLines })
