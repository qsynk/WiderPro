// Layer menu: merging (G88, G90), selection layers (G12) and director
// correction layers (G182).

#include "app/CommandRegistry.h"
#include "app/LayerOps.h"
#include "core/CorrectionLayers.h"
#include "core/Document.h"
#include "core/SelectionLayers.h"
#include "render/MergeLayers.h"

#include <QApplication>
#include <QComboBox>
#include <QDate>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QInputDialog>
#include <QLineEdit>
#include <QMainWindow>
#include <QMessageBox>
#include <QProgressDialog>
#include <QPushButton>
#include <QColorDialog>
#include <QStatusBar>
#include <QVBoxLayout>

#include <memory>

namespace {

using wp::AppContext;

void report(const AppContext &c, const QString &error, const QString &ok)
{
    if (!error.isEmpty()) {
        if (c.window)
            QMessageBox::information(c.window, QObject::tr("Merge Layers"), error);
        return;
    }
    if (c.window && c.window->statusBar())
        c.window->statusBar()->showMessage(ok, 4000);
}

// Runs a merge with a cancelable progress dialog that keeps the UI alive.
void runMerge(const AppContext &c, const std::function<QString(const wp::merge::Progress &)> &fn)
{
    if (!c.doc)
        return;
    auto dlg = std::make_unique<QProgressDialog>(
        QObject::tr("Merging layers..."), QObject::tr("Cancel"), 0, 100, c.window);
    dlg->setWindowModality(Qt::WindowModal);
    // Modal from the first moment (no input window in which the layers could be
    // edited or the document replaced); the merge also stops if the document changes.
    dlg->setMinimumDuration(0);
    dlg->show();
    QProgressDialog *d = dlg.get();
    const QString error = fn([d](int done, int total) {
        d->setMaximum(std::max(1, total));
        d->setValue(done);
        QCoreApplication::processEvents();
        return !d->wasCanceled();
    });
    dlg.reset();
    report(c, error, QObject::tr("Layers merged."));
}

bool canMergeDown(const AppContext &c)
{
    const wp::Layer *l = c.doc ? c.doc->currentLayer() : nullptr;
    if (!l || !l->isDrawingLayer() || !l->parent)
        return false;
    const int i = l->indexInParent();
    return i + 1 < int(l->parent->children.size())
        && l->parent->children[size_t(i + 1)]->isDrawingLayer();
}

bool hasSelectionLayer(const AppContext &c)
{
    return c.doc && !wp::selectionlayer::layers(*c.doc).isEmpty();
}

bool hasCorrections(const AppContext &c)
{
    return c.doc && !wp::corrections::layers(c.doc->scene()).isEmpty();
}

} // namespace

WP_REGISTER_COMMAND({ "layer.transferDown", QT_TRANSLATE_NOOP("wp::Commands", "Transfer to Lower Layer"),
    "Layer", 332, {},
    [](const AppContext &c) {
        runMerge(c, [&](const wp::merge::Progress &p) {
            return wp::merge::transferDown(*c.doc, c.doc->currentLayerUid(), p);
        });
    },
    canMergeDown })

WP_REGISTER_COMMAND({ "layer.mergeDown", QT_TRANSLATE_NOOP("wp::Commands", "Merge Down"),
    "Layer/Merge", 600, "Ctrl+Alt+E",
    [](const AppContext &c) {
        runMerge(c, [&](const wp::merge::Progress &p) {
            return wp::merge::mergeDown(*c.doc, c.doc->currentLayerUid(), p);
        });
    },
    canMergeDown })

WP_REGISTER_COMMAND({ "layer.mergeSelected", QT_TRANSLATE_NOOP("wp::Commands", "Merge Selected Layers"),
    "Layer/Merge", 601, {},
    [](const AppContext &c) {
        const QVector<wp::Uid> uids = wp::layerops::selected(*c.doc);
        if (uids.size() < 2 && c.window)
            QMessageBox::information(c.window, QObject::tr("Merge Layers"),
                QObject::tr("Select two or more layers first."));
        else
            runMerge(c, [&](const wp::merge::Progress &p) {
                return wp::merge::mergeSelected(*c.doc, uids, p);
            });
    },
    [](const AppContext &c) { return c.doc && wp::layerops::selected(*c.doc).size() >= 2; } })

WP_REGISTER_COMMAND({ "layer.mergeVisible", QT_TRANSLATE_NOOP("wp::Commands", "Merge Visible Layers"),
    "Layer/Merge", 602, "Ctrl+Alt+Shift+E",
    [](const AppContext &c) {
        runMerge(c, [&](const wp::merge::Progress &p) { return wp::merge::mergeVisible(*c.doc, p); });
    },
    [](const AppContext &c) { return c.doc && wp::merge::visibleMergeSources(*c.doc).size() >= 2; } })

WP_REGISTER_COMMAND({ "layer.mergeVisibleNew", QT_TRANSLATE_NOOP("wp::Commands", "Merge Visible to New Layer"),
    "Layer/Merge", 603, {},
    [](const AppContext &c) {
        runMerge(c, [&](const wp::merge::Progress &p) {
            return wp::merge::mergeVisibleToNewLayer(*c.doc, p);
        });
    },
    [](const AppContext &c) { return c.doc && !wp::merge::visibleMergeSources(*c.doc).isEmpty(); } })

WP_REGISTER_COMMAND({ "layer.flatten", QT_TRANSLATE_NOOP("wp::Commands", "Flatten Image"),
    "Layer/Merge", 604, {},
    [](const AppContext &c) {
        if (c.window
            && QMessageBox::question(c.window, QObject::tr("Flatten Image"),
                   QObject::tr("Merge everything into one layer? Other layers are deleted (undo "
                               "restores them)."))
                != QMessageBox::Yes)
            return;
        runMerge(c, [&](const wp::merge::Progress &p) { return wp::merge::flatten(*c.doc, p); });
    },
    [](const AppContext &c) { return c.doc && !c.doc->scene().drawingLayers().isEmpty(); } })

// --- Selection layers (G12) ------------------------------------------------------------

WP_REGISTER_COMMAND({ "selection.saveAsLayer", QT_TRANSLATE_NOOP("wp::Commands", "Save Selection as Layer"),
    "Layer/Selection Layer", 640, {},
    [](const AppContext &c) { wp::selectionlayer::save(*c.doc); },
    [](const AppContext &c) { return c.doc && c.doc->hasSelection(); } })

WP_REGISTER_COMMAND({ "selection.loadFromLayer", QT_TRANSLATE_NOOP("wp::Commands", "Load Selection from Layer"),
    "Layer/Selection Layer", 641, {},
    [](const AppContext &c) {
        wp::Uid uid = 0;
        if (const wp::Layer *l = c.doc->currentLayer(); l && l->selectionStore)
            uid = l->uid;
        else if (const QVector<wp::Uid> all = wp::selectionlayer::layers(*c.doc); !all.isEmpty())
            uid = all.first();
        if (uid)
            wp::selectionlayer::load(*c.doc, uid);
    },
    hasSelectionLayer })

// --- Correction layers (G182) ----------------------------------------------------------

namespace {

void newCorrection(const AppContext &c)
{
    if (!c.doc)
        return;
    QDialog dlg(c.window);
    dlg.setWindowTitle(QObject::tr("New Correction Layer"));
    auto *form = new QFormLayout;
    auto *root = new QVBoxLayout(&dlg);
    root->addLayout(form);
    auto *role = new QComboBox(&dlg);
    for (int i = 0; i <= int(wp::CorrectionInfo::Role::Custom); ++i)
        role->addItem(wp::CorrectionInfo::roleName(wp::CorrectionInfo::Role(i)));
    form->addRow(QObject::tr("Role"), role);
    auto *custom = new QLineEdit(&dlg);
    custom->setPlaceholderText(QObject::tr("Custom role name"));
    form->addRow(QObject::tr("Custom role"), custom);
    auto *author = new QLineEdit(&dlg);
    form->addRow(QObject::tr("Author"), author);
    QColor colour(230, 40, 40);
    auto *colourBtn = new QPushButton(&dlg);
    auto paintBtn = [&] { colourBtn->setStyleSheet(QStringLiteral("background:%1").arg(colour.name())); };
    paintBtn();
    QObject::connect(colourBtn, &QPushButton::clicked, &dlg, [&] {
        const QColor picked = QColorDialog::getColor(colour, &dlg);
        if (picked.isValid()) {
            colour = picked;
            paintBtn();
        }
    });
    form->addRow(QObject::tr("Colour"), colourBtn);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    root->addWidget(buttons);
    if (dlg.exec() != QDialog::Accepted)
        return;
    wp::CorrectionInfo info;
    info.role = wp::CorrectionInfo::Role(role->currentIndex());
    info.customRole = custom->text().trimmed();
    info.author = author->text().trimmed();
    info.color = colour;
    info.date = QDate::currentDate();
    wp::corrections::create(*c.doc, info);
}

void filterByAuthor(const AppContext &c)
{
    const QStringList authors = wp::corrections::authors(c.doc->scene());
    bool ok = false;
    const QString all = QObject::tr("(everyone)");
    const QString pick = QInputDialog::getItem(c.window, QObject::tr("Filter Corrections"),
        QObject::tr("Show corrections by:"), QStringList { all } + authors, 0, false, &ok);
    if (!ok)
        return;
    if (pick == all)
        wp::corrections::setVisible(*c.doc, true);
    else
        wp::corrections::showOnlyAuthor(*c.doc, pick);
}

} // namespace

WP_REGISTER_COMMAND({ "layer.newCorrection", QT_TRANSLATE_NOOP("wp::Commands", "New Correction Layer..."),
    "Layer/Corrections", 650, {}, newCorrection, [](const AppContext &c) { return c.doc != nullptr; } })

WP_REGISTER_COMMAND({ "layer.includeCorrectionsInOutput",
    QT_TRANSLATE_NOOP("wp::Commands", "Include Corrections in Output"), "Layer/Corrections", 654, {},
    [](const AppContext &) {
        wp::Scene::setIncludeCorrectionsInOutput(!wp::Scene::includeCorrectionsInOutput());
    },
    {}, [](const AppContext &) { return wp::Scene::includeCorrectionsInOutput(); } })

WP_REGISTER_COMMAND({ "layer.showCorrections", QT_TRANSLATE_NOOP("wp::Commands", "Show All Corrections"),
    "Layer/Corrections", 651, {}, [](const AppContext &c) { wp::corrections::setVisible(*c.doc, true); },
    hasCorrections })

WP_REGISTER_COMMAND({ "layer.hideCorrections", QT_TRANSLATE_NOOP("wp::Commands", "Hide All Corrections"),
    "Layer/Corrections", 652, {}, [](const AppContext &c) { wp::corrections::setVisible(*c.doc, false); },
    hasCorrections })

WP_REGISTER_COMMAND({ "layer.filterCorrections", QT_TRANSLATE_NOOP("wp::Commands", "Filter Corrections by Author..."),
    "Layer/Corrections", 653, {}, filterByAuthor, hasCorrections })
