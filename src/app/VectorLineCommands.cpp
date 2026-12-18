#include "app/CommandRegistry.h"
#include "core/BrushLibrary.h"
#include "geom/BrushVectorStroke.h"
#include "geom/StrokeGeometry.h"
#include "geom/VectorLines.h"
#include "tools/ToolManager.h"
#include "tools/select/SelectTool.h"

#include <QCheckBox>
#include <QComboBox>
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
#include <utility>

namespace wp {
namespace {
    using Indices = QVector<int>;

    SelectTool *selection(const AppContext &c)
    {
        if (!c.tools || !c.doc || c.doc->editingMask() || !c.doc->canEditCurrentLayer()
            || !c.doc->currentDrawing())
            return nullptr;
        return qobject_cast<SelectTool *>(c.tools->currentTool());
    }

    Indices selected(const ArtContent &art, const QSet<Uid> &ids)
    {
        Indices out;
        for (int i = 0; i < art.strokes.size(); ++i)
            if (ids.contains(art.strokes[i].uid) && art.strokes[i].type != StrokeType::Invisible)
                out.append(i);
        return out;
    }

    // The normal Select tool stores each selection in its corresponding art slot.
    // A cel sub-layer uses the current art layer's slot.
    const VectorStroke *firstSelected(const AppContext &c)
    {
        const auto *tool = selection(c);
        if (!tool)
            return nullptr;
        for (int i = 0; i < kArtLayerCount; ++i) {
            const auto &ids = tool->selection().of(ArtLayer(i));
            if (ids.isEmpty())
                continue;
            const auto &art = sel::slotArt(c.doc, *c.doc->currentDrawing(), ArtLayer(i));
            for (const auto &s : art.strokes)
                if (ids.contains(s.uid) && s.type != StrokeType::Invisible)
                    return &s;
        }
        return nullptr;
    }

    bool available(const AppContext &c)
    {
        return firstSelected(c) != nullptr;
    }

    template <typename Fn> bool editLines(const AppContext &c, const QString &title, Fn apply)
    {
        auto *tool = selection(c);
        if (!tool)
            return false;
        DrawingEdit edit(c.doc);
        QString error;
        if (!edit.begin(&error, false)) {
            tool->showMessage(error);
            return false;
        }
        const auto items = tool->selection();
        bool changed = false;
        for (int i = 0; i < kArtLayerCount; ++i) {
            const auto slot = ArtLayer(i);
            if (items.of(slot).isEmpty()
                || (c.doc->currentSubLayer() && c.doc->currentArtLayer() != slot))
                continue;
            auto &art = c.doc->currentSubLayer() ? edit.art() : edit.art(slot);
            const auto indices = selected(art, items.of(slot));
            if (!indices.isEmpty())
                changed |= apply(art.strokes, indices, 1. / std::max(1.e-6, edit.stageScale()));
        }
        if (changed)
            edit.commit(title);
        else
            edit.cancel();
        return changed;
    }

    void simplify(const AppContext &c)
    {
        const auto title = QObject::tr("Simplify Vector Line");
        bool ok = false;
        const double tolerance = QInputDialog::getDouble(
            c.window, title, QObject::tr("Maximum deviation (px)"), 1., .01, 100, 2, &ok);
        if (!ok)
            return;
        editLines(c, title, [&](auto &strokes, const auto &indices, double units) {
            bool changed = false;
            for (int i : indices) {
                auto &s = strokes[i];
                auto points = s.points;
                if (s.closed && !points.isEmpty())
                    points.append(points.first());
                points = geom::simplifyPoints(points, tolerance * units);
                if (s.closed && !points.isEmpty())
                    points.removeLast();
                if (points.size() >= (s.closed ? 3 : 2) && points.size() < s.points.size()) {
                    s.points = std::move(points);
                    changed = true;
                }
            }
            return changed;
        });
    }

    void connectSelected(const AppContext &c)
    {
        auto *tool = selection(c);
        if (!tool)
            return;
        int count = 0;
        for (const auto &ids : tool->selection().ids)
            count += int(ids.size());
        if (count != 2
            || !editLines(
                c, QObject::tr("Connect Vector Lines"), [](auto &strokes, const auto &idx, double) {
                    if (idx.size() != 2 || !geom::connectLines(strokes[idx[0]], strokes[idx[1]]))
                        return false;
                    strokes.removeAt(idx[1]);
                    return true;
                }))
            tool->showMessage(QObject::tr("Select two open vector lines on the same art layer."));
    }

    QDoubleSpinBox *number(QFormLayout *form, const QString &label, double value, double low,
        double high, const QString &suffix)
    {
        auto *spin = new QDoubleSpinBox;
        spin->setRange(low, high);
        spin->setValue(value);
        spin->setSuffix(suffix);
        form->addRow(label, spin);
        return spin;
    }

    bool accept(QDialog &dlg, QFormLayout *form)
    {
        auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
        form->addRow(buttons);
        QObject::connect(buttons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
        QObject::connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
        return dlg.exec() == QDialog::Accepted;
    }

    double drawingScale(const AppContext &c)
    {
        const auto t = sel::currentLocalToStage(c.doc);
        return std::max(1.e-6, std::sqrt(std::abs(t.determinant())));
    }

    void restyle(const AppContext &c)
    {
        const auto *first = firstSelected(c);
        if (!first)
            return;
        QDialog dlg(c.window);
        dlg.setWindowTitle(QObject::tr("Change Vector Line Style"));
        auto *form = new QFormLayout(&dlg);
        auto *presets = new QComboBox;
        presets->addItem(QObject::tr("Keep current brush"));
        auto *lib = BrushLibrary::instance();
        for (const auto *p : lib->allPresets())
            if (p->blend == BrushBlend::Normal)
                presets->addItem(p->name, p->id);
        form->addRow(QObject::tr("Brush"), presets);
        auto *setWidth = new QCheckBox(QObject::tr("Set width"));
        auto *size = new QDoubleSpinBox;
        size->setRange(.1, 2000);
        size->setValue(first->width * drawingScale(c));
        size->setSuffix(QObject::tr(" px"));
        size->setEnabled(false);
        QObject::connect(setWidth, &QCheckBox::toggled, size, &QWidget::setEnabled);
        form->addRow(setWidth, size);
        auto *colour = new QCheckBox(QObject::tr("Use current drawing colour"));
        form->addRow(colour);
        form->addRow(
            new QLabel(QObject::tr("The preset applies its vector width, taper and opacity.")));
        if (!accept(dlg, form))
            return;
        const auto *chosen = lib->preset(presets->currentData().toString());
        if (!chosen && !setWidth->isChecked() && !colour->isChecked())
            return;
        editLines(c, dlg.windowTitle(), [&](auto &strokes, const auto &indices, double units) {
            for (int i : indices) {
                auto &s = strokes[i];
                if (chosen) {
                    QVector<PenSample> samples;
                    samples.reserve(s.points.size());
                    for (const auto &p : std::as_const(s.points)) {
                        PenSample v;
                        v.pos = p.pos;
                        v.pressure = p.pressure;
                        v.tiltX = p.tiltX;
                        v.tiltY = p.tiltY;
                        samples.append(v);
                    }
                    auto preset = *chosen;
                    preset.smoothing = 0;
                    auto styled = geom::buildBrushVectorStroke(preset, samples, s.color, units);
                    styled.uid = s.uid;
                    styled.closed = s.closed;
                    styled.smooth = s.smooth;
                    styled.modifiers = s.modifiers;
                    if (styled.isValid())
                        s = std::move(styled);
                }
                if (setWidth->isChecked()) {
                    const double width = size->value() * units;
                    s.minWidth *= width / std::max(1.e-6, double(s.width));
                    s.width = float(width);
                }
                if (colour->isChecked())
                    s.color = c.doc->currentColor();
            }
            return true;
        });
    }

    void modifiers(const AppContext &c)
    {
        const auto *first = firstSelected(c);
        if (!first)
            return;
        const auto before = first->modifiers;
        QDialog dlg(c.window);
        dlg.setWindowTitle(QObject::tr("Stroke Modifiers"));
        auto *form = new QFormLayout(&dlg);
        auto *duration = new QSpinBox;
        duration->setRange(0, 100000);
        duration->setValue(before.buildFrames);
        duration->setSpecialValueText(QObject::tr("Off"));
        form->addRow(QObject::tr("Draw-on frames"), duration);
        const auto px = QObject::tr(" px");
        const auto scale = drawingScale(c);
        auto *boil = number(form, QObject::tr("Line boil"), before.boil * scale, 0, 64, px);
        auto *step = new QSpinBox;
        step->setRange(1, 240);
        step->setValue(before.boilStep);
        form->addRow(QObject::tr("Change every (frames)"), step);
        auto *grain = number(form, QObject::tr("Pencil grain (solid lines)"), before.grain * 100,
            0, 100, QObject::tr("%"));
        grain->setObjectName("pencilGrain");
        auto *grainScale = number(form, QObject::tr("Grain size"), before.grainScale * 100,
            25, 800, QObject::tr("%"));
        grainScale->setObjectName("grainScale");
        auto *grainStep = new QSpinBox;
        grainStep->setObjectName("grainStep");
        grainStep->setRange(1, 240);
        grainStep->setValue(before.grainStep);
        form->addRow(QObject::tr("Change grain every (frames)"), grainStep);
        auto *width = number(
            form, QObject::tr("Thickness"), before.thickness * 100, 1, 2000, QObject::tr("%"));
        auto *dash = number(form, QObject::tr("Dash"), before.dash * scale, 0, 1000, px);
        auto *gap = number(form, QObject::tr("Gap"), before.gap * scale, 0, 1000, px);
        form->addRow(new QLabel(QObject::tr(
            "Timing restarts with each exposure. Set both dash and gap to enable dashes.")));
        auto *reset = new QPushButton(QObject::tr("Reset Modifiers"));
        form->addRow(reset);
        QObject::connect(reset, &QPushButton::clicked, &dlg, [&] {
            duration->setValue(0);
            boil->setValue(0);
            step->setValue(2);
            grain->setValue(0);
            grainScale->setValue(100);
            grainStep->setValue(2);
            width->setValue(100);
            dash->setValue(0);
            gap->setValue(0);
        });
        if (!accept(dlg, form))
            return;
        editLines(c, dlg.windowTitle(), [&](auto &strokes, const auto &indices, double units) {
            const StrokeModifiers m { duration->value(), boil->value() * units, step->value(),
                width->value() * .01, dash->value() * units, gap->value() * units,
                grain->value() * .01, grainStep->value(), grainScale->value() * .01 };
            for (int i : indices)
                strokes[i].modifiers = m;
            return true;
        });
    }
} // namespace

WP_REGISTER_COMMAND(
    { "drawing.simplifyLines", QT_TRANSLATE_NOOP("wp::Commands", "Simplify Vector Line…"),
        "Drawing/Vector Lines", 100, { }, simplify, available })
WP_REGISTER_COMMAND(
    { "drawing.connectLines", QT_TRANSLATE_NOOP("wp::Commands", "Connect Vector Lines"),
        "Drawing/Vector Lines", 101, { }, connectSelected, available })
WP_REGISTER_COMMAND(
    { "drawing.restyleLines", QT_TRANSLATE_NOOP("wp::Commands", "Change Vector Line Style…"),
        "Drawing/Vector Lines", 102, { }, restyle, available })
WP_REGISTER_COMMAND(
    { "drawing.strokeModifiers", QT_TRANSLATE_NOOP("wp::Commands", "Stroke Modifiers…"),
        "Drawing/Vector Lines", 103, { }, modifiers, available })
} // namespace wp
