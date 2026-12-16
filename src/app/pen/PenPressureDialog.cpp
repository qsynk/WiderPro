#include "app/pen/PenPressureDialog.h"

#include "app/CommandRegistry.h"
#include "app/Preferences.h"
#include "app/pen/PressureTestArea.h"
#include "widgets/ResponseCurveEditor.h"

#include <QDialogButtonBox>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QMainWindow>
#include <QPushButton>
#include <QSlider>
#include <QVBoxLayout>

#include <algorithm>

namespace wp {

PenPressureDialog::PenPressureDialog(QWidget *parent)
    : QDialog(parent)
{
    setWindowTitle(tr("Pen Pressure Settings"));
    setModal(true);

    m_curve = m_base = Preferences::instance()->pressureCurve();

    m_editor = new ResponseCurveEditor(this);
    m_editor->setMinimumSize(280, 260);
    m_editor->setCurve(m_curve);
    m_test = new PressureTestArea(this);
    m_test->setCurve(m_curve);

    auto *heading = new QLabel(tr("Pressure curve"), this);
    heading->setStyleSheet(QStringLiteral("font-weight: 600;"));
    m_name = new QLabel(this);
    m_name->setProperty("dim", true);
    auto *axes = new QLabel(tr("Pen pressure in (horizontal) → pressure used by brushes (vertical)"), this);
    axes->setProperty("dim", true);
    axes->setWordWrap(true);

    auto *presets = new QHBoxLayout;
    const QStringList names = pressurePresetNames();
    for (int i = 0; i < names.size(); ++i) {
        auto *b = new QPushButton(names[i], this);
        m_presetButtons.push_back(b);
        presets->addWidget(b);
        connect(b, &QPushButton::clicked, this,
            [this, i]() { setWorkingCurve(pressurePresetCurve(PressurePreset(i)), true); });
    }

    auto *left = new QVBoxLayout;
    auto *titleRow = new QHBoxLayout;
    titleRow->addWidget(heading);
    titleRow->addStretch();
    titleRow->addWidget(m_name);
    left->addLayout(titleRow);
    left->addWidget(m_editor, 1);
    left->addWidget(axes);
    left->addLayout(presets);

    // Right: test area and "Adjust by drawing".
    auto *testTitle = new QLabel(tr("Test area"), this);
    testTitle->setStyleSheet(QStringLiteral("font-weight: 600;"));
    auto *testHint = new QLabel(
        tr("Draw with your pen: the line gets thicker the harder you press. "
           "Double-click to clear."),
        this);
    testHint->setWordWrap(true);
    testHint->setProperty("dim", true);

    auto *calib = new QGroupBox(tr("Adjust by drawing"), this);
    auto *cv = new QVBoxLayout(calib);
    m_status = new QLabel(this);
    m_status->setWordWrap(true);
    m_slider = new QSlider(Qt::Horizontal, this);
    m_slider->setRange(0, 100);
    m_slider->setValue(100);
    m_strengthLabel = new QLabel(this);
    m_clearSamples = new QPushButton(tr("Clear samples"), this);
    auto *strengthRow = new QHBoxLayout;
    strengthRow->addWidget(new QLabel(tr("Strength"), this));
    strengthRow->addWidget(m_slider, 1);
    strengthRow->addWidget(m_strengthLabel);
    cv->addWidget(m_status);
    cv->addLayout(strengthRow);
    auto *clearRow = new QHBoxLayout;
    clearRow->addStretch();
    clearRow->addWidget(m_clearSamples);
    cv->addLayout(clearRow);

    auto *right = new QVBoxLayout;
    right->addWidget(testTitle);
    right->addWidget(testHint);
    right->addWidget(m_test, 1);
    right->addWidget(calib);

    auto *columns = new QHBoxLayout;
    columns->addLayout(left, 5);
    columns->addSpacing(8);
    columns->addLayout(right, 6);

    auto *buttons = new QDialogButtonBox(
        QDialogButtonBox::Ok | QDialogButtonBox::Cancel | QDialogButtonBox::RestoreDefaults, this);
    buttons->button(QDialogButtonBox::RestoreDefaults)->setText(tr("Reset"));
    buttons->button(QDialogButtonBox::RestoreDefaults)->setToolTip(tr("Back to the linear curve"));
    connect(buttons, &QDialogButtonBox::accepted, this, &PenPressureDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(buttons->button(QDialogButtonBox::RestoreDefaults), &QPushButton::clicked, this,
        &PenPressureDialog::reset);

    auto *root = new QVBoxLayout(this);
    root->addLayout(columns, 1);
    root->addWidget(buttons);

    connect(m_editor, &ResponseCurveEditor::curveChanged, this,
        [this](const ResponseCurve &c) { setWorkingCurve(c, true); });
    connect(m_test, &PressureTestArea::strokeFinished, this,
        &PenPressureDialog::addCalibrationStroke);
    connect(m_test, &PressureTestArea::livePressure, this,
        [this](double raw) { m_editor->setMarker(raw); });
    connect(m_slider, &QSlider::valueChanged, this, [this](int v) { setStrength(v / 100.0); });
    connect(m_clearSamples, &QPushButton::clicked, this, &PenPressureDialog::clearCalibration);

    refreshTexts();
    resize(820, 520);
}

void PenPressureDialog::setCurve(const ResponseCurve &curve)
{
    setWorkingCurve(curve, true);
}

void PenPressureDialog::setWorkingCurve(const ResponseCurve &curve, bool asBase)
{
    m_curve = curve;
    if (asBase)
        m_base = curve;
    if (m_editor->curve() != curve)
        m_editor->setCurve(curve);
    m_test->setCurve(curve);
    refreshTexts();
}

void PenPressureDialog::addCalibrationStroke(const QVector<double> &rawPressures)
{
    const QVector<double> trimmed = trimStrokeSamples(sanitizePressureSamples(rawPressures));
    if (trimmed.isEmpty())
        return;
    m_samples += trimmed;
    ++m_strokeCount;
    recompute();
}

void PenPressureDialog::clearCalibration()
{
    const bool hadFit = m_fit.ok();
    m_samples.clear();
    m_strokeCount = 0;
    m_fit = {};
    m_editor->setHistogram({});
    if (hadFit)
        setWorkingCurve(m_base, false);
    refreshTexts();
}

void PenPressureDialog::setStrength(double strength)
{
    m_strength = std::clamp(strength, 0.0, 1.0);
    const int v = int(m_strength * 100 + 0.5);
    if (m_slider->value() != v) {
        const bool blocked = m_slider->blockSignals(true);
        m_slider->setValue(v);
        m_slider->blockSignals(blocked);
    }
    recompute();
}

void PenPressureDialog::recompute()
{
    m_editor->setHistogram(pressureHistogram(m_samples));
    m_fit = fitPressureCurve(m_samples);
    if (m_fit.ok())
        setWorkingCurve(blendResponseCurves(m_base, m_fit.curve, m_strength), false);
    else
        setWorkingCurve(m_base, false);
}

void PenPressureDialog::reset()
{
    m_samples.clear();
    m_strokeCount = 0;
    m_fit = {};
    m_editor->setHistogram({});
    m_test->clear();
    setStrength(1.0);
    setWorkingCurve(ResponseCurve::linear(), true);
}

void PenPressureDialog::accept()
{
    Preferences::instance()->setPressureCurve(m_curve);
    QDialog::accept();
}

void PenPressureDialog::refreshTexts()
{
    m_name->setText(pressureCurveName(m_curve));
    const int percent = int(m_strength * 100 + 0.5);
    m_strengthLabel->setText(QStringLiteral("%1%").arg(percent));
    m_slider->setEnabled(m_fit.ok());
    m_clearSamples->setEnabled(m_strokeCount > 0);
    const QString intro = tr("Draw several normal strokes in the test area, the way you usually "
                             "draw. Light, typical and heavy pressure are then mapped to about "
                             "0.08, 0.5 and 1.0.");
    QString text;
    if (m_strokeCount == 0)
        text = intro;
    else if (m_fit.status == PressureFitResult::Status::TooFewSamples)
        text = tr("%1 strokes, %2 samples: keep drawing, more strokes are needed.")
                   .arg(m_strokeCount)
                   .arg(m_samples.size());
    else if (m_fit.status == PressureFitResult::Status::ConstantPressure)
        text = tr("Your pressure hardly varied. Draw with natural light and heavy strokes.");
    else
        text = tr("%1 strokes, %2 samples. Light %3, typical %4, heavy %5 (raw pressure).")
                   .arg(m_strokeCount)
                   .arg(m_samples.size())
                   .arg(m_fit.light, 0, 'f', 2)
                   .arg(m_fit.typical, 0, 'f', 2)
                   .arg(m_fit.heavy, 0, 'f', 2);
    m_status->setText(text);
}

void PenPressureDialog::run(QWidget *parent)
{
    PenPressureDialog dlg(parent);
    dlg.exec();
}

WP_REGISTER_COMMAND({ "pen.pressureSettings",
    QT_TRANSLATE_NOOP("wp::Commands", "Pen &Pressure Settings..."), "File", 800, {},
    [](const AppContext &ctx) { PenPressureDialog::run(static_cast<QWidget *>(ctx.window)); } })

} // namespace wp
