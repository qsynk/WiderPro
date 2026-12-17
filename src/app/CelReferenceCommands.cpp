#include "app/CelReferences.h"
#include "app/CommandRegistry.h"

#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QMainWindow>
#include <QMessageBox>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QVBoxLayout>

#include <algorithm>
#include <utility>

namespace wp {
namespace {
    void warn(QWidget *parent, const QString &error)
    {
        if (!error.isEmpty())
            QMessageBox::warning(parent, QObject::tr("Cel References"), error);
    }
    bool hasDrawing(const AppContext &c)
    {
        return c.doc && c.doc->currentDrawing() && !c.doc->editingMask()
            && c.doc->canEditCurrentLayer();
    }

    void editReferences(const AppContext &c)
    {
        if (!hasDrawing(c))
            return;
        auto &doc = *c.doc;
        auto &scene = doc.scene();
        auto refs = doc.currentDrawing()->references;
        QDialog dialog(c.window);
        dialog.setWindowTitle(QObject::tr("References for %1 · %2")
                .arg(doc.currentLayer()->name, doc.currentDrawing()->name));
        auto *layout = new QVBoxLayout(&dialog);
        layout->addWidget(new QLabel(
            QObject::tr("Snapshots travel with this drawing. Shift+L toggles the light table.")));
        auto *list = new QListWidget;
        list->setIconSize({ 100, 64 });
        list->setMinimumSize(420, 220);
        layout->addWidget(list);
        auto *row = new QHBoxLayout;
        auto *opacity = new QSpinBox;
        opacity->setRange(0, 100);
        opacity->setSuffix(QObject::tr(" %"));
        auto *remove = new QPushButton(QObject::tr("Remove"));
        row->addWidget(new QLabel(QObject::tr("Opacity")));
        row->addWidget(opacity);
        row->addStretch();
        row->addWidget(remove);
        layout->addLayout(row);
        auto *sourceRow = new QHBoxLayout;
        auto *layers = new QComboBox;
        layers->addItem(QObject::tr("Visible layers"));
        for (auto *l : scene.drawingLayers())
            layers->addItem(l->name, QVariant::fromValue(l->uid));
        auto *frame = new QSpinBox;
        frame->setRange(1, scene.frameCount);
        frame->setValue(doc.currentFrame() + 1);
        frame->setPrefix(QObject::tr("Frame "));
        auto *pin = new QPushButton(QObject::tr("Pin"));
        auto *file = new QPushButton(QObject::tr("Add Image…"));
        sourceRow->addWidget(layers, 1);
        sourceRow->addWidget(frame);
        sourceRow->addWidget(pin);
        sourceRow->addWidget(file);
        layout->addLayout(sourceRow);
        auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
        layout->addWidget(buttons);
        auto refresh = [&] {
            const int i = list->currentRow();
            const bool selected = i >= 0 && i < refs.size();
            remove->setEnabled(selected);
            opacity->setEnabled(selected);
            pin->setEnabled(refs.size() < 8);
            file->setEnabled(refs.size() < 8);
            QSignalBlocker block(opacity);
            opacity->setValue(selected ? qRound(refs[i].opacity * 100) : 0);
        };
        auto rebuild = [&](int selected) {
            QSignalBlocker block(list);
            list->clear();
            for (const auto &ref : std::as_const(refs)) {
                auto *item = new QListWidgetItem(
                    QIcon(QPixmap::fromImage(
                        ref.image.scaled(100, 64, Qt::KeepAspectRatio, Qt::SmoothTransformation))),
                    ref.label, list);
                item->setCheckState(ref.visible ? Qt::Checked : Qt::Unchecked);
            }
            list->setCurrentRow(std::min(selected, int(refs.size()) - 1));
            refresh();
        };
        rebuild(0);
        QObject::connect(list, &QListWidget::currentRowChanged, &dialog, refresh);
        QObject::connect(list, &QListWidget::itemChanged, &dialog, [&](QListWidgetItem *item) {
            const int index = list->row(item);
            if (index >= 0 && index < refs.size())
                refs[index].visible = item->checkState() == Qt::Checked;
        });
        QObject::connect(opacity, &QSpinBox::valueChanged, &dialog, [&](int value) {
            if (list->currentRow() >= 0)
                refs[list->currentRow()].opacity = value / 100.;
        });
        QObject::connect(remove, &QPushButton::clicked, &dialog, [&] {
            const int index = list->currentRow();
            if (index >= 0) {
                refs.removeAt(index);
                rebuild(index);
            }
        });
        QObject::connect(pin, &QPushButton::clicked, &dialog, [&] {
            const auto *layer = scene.findLayer(layers->currentData().toULongLong());
            const int f = frame->value() - 1;
            if (layer && !layer->drawingAt(layer->sourceFrame(f))) {
                warn(&dialog, QObject::tr("That layer has no drawing at the selected frame."));
                return;
            }
            const auto image = references::capture(scene, layer, f);
            if (image.isNull()) {
                warn(&dialog, QObject::tr("Could not capture the reference."));
                return;
            }
            refs.append(CelReference {
                QObject::tr("%1 · Frame %2").arg(layers->currentText()).arg(f + 1), image });
            rebuild(int(refs.size()) - 1);
        });
        QObject::connect(file, &QPushButton::clicked, &dialog, [&] {
            const auto path = QFileDialog::getOpenFileName(&dialog, QObject::tr("Reference Image"),
                { }, QObject::tr("Images (*.png *.jpg *.jpeg *.bmp *.webp)"));
            if (path.isEmpty())
                return;
            QImage img;
            const auto error = references::readImage(path, &img);
            if (!error.isEmpty()) {
                warn(&dialog, error);
                return;
            }
            refs.append(CelReference { QFileInfo(path).fileName(), img });
            rebuild(int(refs.size()) - 1);
        });
        QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
        QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
        QObject::connect(&doc, &Document::currentLayerChanged, &dialog, &QDialog::reject);
        QObject::connect(&doc, &Document::currentFrameChanged, &dialog, &QDialog::reject);
        QObject::connect(&doc, &Document::documentReset, &dialog, &QDialog::reject);
        if (dialog.exec() == QDialog::Accepted)
            warn(c.window, references::apply(doc, refs));
    }

    bool canSetPlayback(const AppContext &c)
    {
        const auto *l = c.doc ? c.doc->currentLayer() : nullptr;
        return l && l->isDrawingLayer() && !l->selectionStore && !l->isEffectivelyLocked();
    }
    void editPlayback(const AppContext &c)
    {
        if (!canSetPlayback(c))
            return;
        auto &doc = *c.doc;
        const auto *l = doc.currentLayer();
        const auto uid = l->uid;
        const auto before = l->playback;
        using Mode = CelPlayback::Mode;
        QDialog dialog(c.window);
        dialog.setWindowTitle(QObject::tr("Cel Playback"));
        auto *form = new QFormLayout(&dialog);
        auto *mode = new QComboBox;
        mode->addItems({ QObject::tr("Normal"), QObject::tr("Loop with offset"),
            QObject::tr("Fixed frame"), QObject::tr("Reverse"), QObject::tr("Ping-pong") });
        mode->setCurrentIndex(int(before.mode));
        form->addRow(QObject::tr("Playback"), mode);
        const int count = doc.scene().frameCount;
        auto field = [&](const QString &label, int value) {
            auto *box = new QSpinBox;
            box->setRange(1, count);
            box->setValue(value);
            form->addRow(label, box);
            return box;
        };
        auto *offset = field(QObject::tr("Offset in frames"), 1);
        offset->setRange(-100000, 100000);
        offset->setValue(before.mode == Mode::Fixed ? 0 : before.offset);
        auto *fixed = field(QObject::tr("Fixed frame"),
            before.mode == Mode::Fixed ? before.offset + 1 : doc.currentFrame() + 1);
        auto *first = field(QObject::tr("First source frame"), before.first + 1);
        auto *last
            = field(QObject::tr("Last source frame"), before.last < 0 ? count : before.last + 1);
        auto *note = new QLabel(
            QObject::tr("Playback changes the drawing shown on the canvas and in renders. The "
                        "exposure sheet stays unchanged. Return to Normal to draw."));
        note->setWordWrap(true);
        form->addRow(note);
        auto update = [&] {
            const auto m = Mode(mode->currentIndex());
            fixed->setEnabled(m == Mode::Fixed);
            for (auto *spin : { first, last, offset })
                spin->setEnabled(m != Mode::Normal && m != Mode::Fixed);
            last->setMinimum(first->value());
        };
        QObject::connect(mode, &QComboBox::currentIndexChanged, &dialog, update);
        QObject::connect(first, &QSpinBox::valueChanged, &dialog, update);
        update();
        auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
        form->addRow(buttons);
        QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
        QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
        if (dialog.exec() != QDialog::Accepted)
            return;
        CelPlayback after;
        after.mode = Mode(mode->currentIndex());
        if (after.mode == Mode::Fixed)
            after.offset = fixed->value() - 1;
        else if (after.mode != Mode::Normal) {
            after.offset = offset->value();
            after.first = first->value() - 1;
            after.last = last->value() == count ? -1 : last->value() - 1;
        }
        doc.modifyLayer(uid, dialog.windowTitle(), [&](Layer &layer) { layer.playback = after; });
    }
}
WP_REGISTER_COMMAND({ "view.celReferences", QT_TRANSLATE_NOOP("wp::Commands", "Cel References…"),
    "View", 311, { }, editReferences, hasDrawing })
WP_REGISTER_COMMAND({ "layer.celPlayback", QT_TRANSLATE_NOOP("wp::Commands", "Cel Playback…"),
    "Layer", 353, { }, editPlayback, canSetPlayback })
WP_REGISTER_COMMAND(
    { "view.otherCuts", QT_TRANSLATE_NOOP("wp::Commands", "Load Neighbouring Onion Skins…"), "View",
        312, { }, [](const AppContext &c) {
            const auto path = QFileDialog::getOpenFileName(c.window,
                QObject::tr("Choose an Episode Containing This Cut"), { },
                QObject::tr("WiderPro Episode (*.wpep)"));
            if (!path.isEmpty())
                warn(c.window, references::loadNeighbours(*c.doc, path));
        } })
WP_REGISTER_COMMAND({ "view.clearOtherCuts",
    QT_TRANSLATE_NOOP("wp::Commands", "Clear Neighbouring Onion Skins"), "View", 313, { },
    [](const AppContext &c) {
        auto o = c.doc->onionSkin();
        o.previousCut = { };
        o.nextCut = { };
        c.doc->setOnionSkin(o);
    },
    [](const AppContext &c) {
        return c.doc
            && (!c.doc->onionSkin().previousCut.isNull() || !c.doc->onionSkin().nextCut.isNull());
    } })
} // namespace wp
