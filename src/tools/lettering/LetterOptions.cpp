#include "tools/lettering/LetterOptions.h"

#include "widgets/OptionsForm.h"

#include <QCoreApplication>
#include <QFontComboBox>

namespace wp {

void addLetterRows(OptionsForm &form, lettering::TextStyle &style,
    const std::function<void(bool more)> &changed)
{
    const auto tr = [](const char *text) { return QCoreApplication::translate("wp::Lettering", text); };
    auto *combo = new QFontComboBox;
    combo->setMinimumContentsLength(8);
    combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    if (style.family.isEmpty())
        style.family = combo->currentFont().family();
    else
        combo->setCurrentFont(QFont(style.family));
    QObject::connect(combo, &QFontComboBox::currentFontChanged, &form, [&style, changed](const QFont &font) {
        style.family = font.family();
        changed(false);
    });
    form.addFullWidthWidget(combo);

    const auto slider = [&form, changed](const QString &label, double min, double max, double value,
                            const QString &suffix, const std::function<void(double)> &set) {
        SliderSpin *s = form.addSlider(label, min, max, value, 0,
            [set, changed](double v) {
                set(v);
                changed(true);
            },
            suffix);
        QObject::connect(s, &kit::SliderBar::editingFinished, &form, [changed]() { changed(false); });
    };
    const auto check = [&form, changed](const QString &label, bool value, const std::function<void(bool)> &set) {
        form.addCheck(label, value, [set, changed](bool on) {
            set(on);
            changed(false);
        });
    };
    slider(tr("Size"), 6, 400, style.size, tr(" px"), [&style](double v) { style.size = v; });
    check(tr("Bold"), style.bold, [&style](bool on) { style.bold = on; });
    check(tr("Italic"), style.italic, [&style](bool on) { style.italic = on; });
    form.addButtonRow(tr("Align"), { tr("Left"), tr("Centre"), tr("Right") }, style.align,
        [&style, changed](int i) {
            style.align = i;
            changed(false);
        });
    check(tr("Upper case"), style.upper, [&style](bool on) { style.upper = on; });
    slider(tr("Line spacing"), 50, 300, style.leading * 100, tr(" %"),
        [&style](double v) { style.leading = v / 100; });
    slider(tr("Letter spacing"), -10, 60, style.tracking, tr(" %"), [&style](double v) { style.tracking = v; });
    slider(tr("Letter outline"), 0, 40, style.edge, tr(" px"), [&style](double v) { style.edge = v; });
}

} // namespace wp
