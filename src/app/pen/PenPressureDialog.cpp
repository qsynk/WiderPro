#include "app/pen/PenPressureDialog.h"

#include "app/CommandRegistry.h"
#include "app/Preferences.h"
#include "app/pen/PressureTestArea.h"
#include "widgets/ResponseCurveEditor.h"

#include <QCheckBox>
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
    m_threshold = Preferences::instance()->pressureThreshold();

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

    m_calibrate = new QPushButton(tr("Calibrate"), this);
    m_calibrate->setToolTip(tr("Draw one light and one hard stroke in the test area."));
    connect(m_calibrate, &QPushButton::clicked, this, &PenPressureDialog::startCalibration);
    left->addWidget(m_calibrate);

    auto *lightest = new QHBoxLayout;
    lightest->addWidget(new QLabel(tr("Ignore lighter than"), this));
    m_thresholdSlider = new QSlider(Qt::Horizontal, this);
    m_thresholdSlider->setRange(0, 30);
    m_thresholdSlider->setValue(int(m_threshold * 100 + 0.5));
    m_thresholdSlider->setToolTip(tr("Against blobs where the pen lands: pressure below this counts as none."));
    m_thresholdLabel = new QLabel(this);
    lightest->addWidget(m_thresholdSlider, 1);
    lightest->addWidget(m_thresholdLabel);
    left->addLayout(lightest);
    connect(m_thresholdSlider, &QSlider::valueChanged, this, [this](int v) {
        m_threshold = v / 100.0;
        refreshTexts();
    });

    m_ownCurve = new QCheckBox(this);
    left->addWidget(m_ownCurve);
    connect(m_ownCurve, &QCheckBox::clicked, this, [this](bool on) {
        Preferences::instance()->setDeviceCurveEnabled(on);
        showDevice();
    });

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
    m_readout = new QLabel(this);
    m_readout->setWordWrap(true);
    m_readout->setProperty("dim", true);
    right->addWidget(m_readout);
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
    connect(m_test, &PressureTestArea::reading, this, &PenPressureDialog::showReading);
    connect(m_slider, &QSlider::valueChanged, this, [this](int v) { setStrength(v / 100.0); });
    connect(m_clearSamples, &QPushButton::clicked, this, &PenPressureDialog::clearCalibration);

    showReading({});
    showDevice();
    refreshTexts();
    resize(820, 600);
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

void PenPressureDialog::startCalibration()
{
    clearCalibration();
    m_step = 1;
    refreshTexts();
}

void PenPressureDialog::showDevice()
{
    Preferences *prefs = Preferences::instance();
    const QString name = prefs->penDevice();
    m_ownCurve->setVisible(!name.isEmpty());
    m_ownCurve->setText(tr("A curve of its own for %1").arg(name));
    m_ownCurve->setChecked(prefs->hasDeviceCurve());
}

void PenPressureDialog::deviceChanged(const QString &name)
{
    Preferences *prefs = Preferences::instance();
    prefs->setPenDevice(name);
    // Another pen tablet: show its curve.
    setWorkingCurve(prefs->pressureCurve(), true);
    showDevice();
}

void PenPressureDialog::showReading(const PenReading &now)
{
    if (!now.device.isEmpty() && now.device != Preferences::instance()->penDevice())
        deviceChanged(now.device);
    QStringList buttons;
    if (now.buttons & Qt::LeftButton)
        buttons << tr("tip");
    if (now.buttons & Qt::RightButton)
        buttons << tr("lower button");
    if (now.buttons & Qt::MiddleButton)
        buttons << tr("upper button");
    if (now.eraserEnd)
        buttons << tr("eraser end");
    m_readout->setText(tr("Pressure %1 %   Tilt %2, %3   Rotation %4   Speed %5 px/s\nPressed: %6\nDevice: %7")
            .arg(int(now.pressure * 100 + 0.5))
            .arg(int(now.tiltX))
            .arg(int(now.tiltY))
            .arg(int(now.rotation))
            .arg(int(now.speed))
            .arg(buttons.isEmpty() ? tr("nothing") : buttons.join(QStringLiteral(", ")))
            .arg(Preferences::instance()->penDevice().isEmpty() ? tr("no pen seen yet")
                                                                : Preferences::instance()->penDevice()));
}

void PenPressureDialog::addCalibrationStroke(const QVector<double> &rawPressures)
{
    if (m_step) {
        const QVector<double> stroke = trimStrokeSamples(sanitizePressureSamples(rawPressures));
        if (stroke.size() < 4)
            return;
        if (m_step == 1) {
            m_light = pressurePercentile(stroke, 0.5);
            m_step = 2;
        } else {
            const double hard = pressurePercentile(stroke, 0.9);
            if (hard - m_light < 0.08)
                return; // Not clearly harder: draw it again
            m_step = 0;
            // From nothing at the light stroke to the top at the hard one.
            const double start = m_light * 0.5;
            QVector<QPointF> points { { 0, 0 } };
            if (start > 0.003)
                points << QPointF(start, 0);
            points << QPointF(hard, 1);
            if (hard < 0.995)
                points << QPointF(1, 1);
            setWorkingCurve(ResponseCurve(points), true);
        }
        refreshTexts();
        return;
    }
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
    m_step = 0;
    m_thresholdSlider->setValue(0);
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
    Preferences::instance()->setPressureThreshold(m_threshold);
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
    if (m_step == 1)
        text = tr("Calibrate: draw one stroke as lightly as you ever do.");
    else if (m_step == 2)
        text = tr("Now one stroke as hard as you ever press.");
    m_status->setText(text);
    m_thresholdLabel->setText(QStringLiteral("%1%").arg(int(m_threshold * 100 + 0.5)));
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
