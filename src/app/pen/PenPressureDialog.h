#pragma once

#include "app/pen/PressureCalibration.h"
#include "app/pen/PressureTestArea.h"
#include "core/BrushPreset.h"

#include <QDialog>
#include <QVector>

class QCheckBox;
class QLabel;
class QPushButton;
class QSlider;

namespace wp {

class ResponseCurveEditor;

// Pen Pressure Settings: edit the global pressure curve (editor, presets) or
// let it be fitted to how the user really draws ("Adjust by drawing").
// Nothing is stored until OK; Cancel keeps the old curve.
class PenPressureDialog : public QDialog {
    Q_OBJECT

public:
    explicit PenPressureDialog(QWidget *parent = nullptr);

    ResponseCurve curve() const { return m_curve; } // The working curve
    void setCurve(const ResponseCurve &curve); // Also the base the fit blends from

    // Calibration (the test area feeds this; also called by the tests).
    void addCalibrationStroke(const QVector<double> &rawPressures);
    void clearCalibration();
    int calibrationStrokeCount() const { return m_strokeCount; }
    int calibrationSampleCount() const { return int(m_samples.size()); }
    const PressureFitResult &fit() const { return m_fit; }
    double strength() const { return m_strength; }
    void setStrength(double strength); // 0 = previous curve, 1 = fitted

    void reset(); // Linear curve, no calibration samples
    // "Calibrate": one light stroke and one hard one set where the curve
    // starts and where it reaches the top.
    void startCalibration();
    bool isCalibrating() const { return m_step != 0; }
    void showReading(const PenReading &now);
    void accept() override; // Stores the working curve in Preferences

    ResponseCurveEditor *editor() const { return m_editor; }
    PressureTestArea *testArea() const { return m_test; }
    // Used by the Preferences page.
    static void run(QWidget *parent);

private:
    void setWorkingCurve(const ResponseCurve &curve, bool asBase);
    void recompute();
    void refreshTexts();

    ResponseCurve m_curve; // Shown and tested
    ResponseCurve m_base; // The curve before calibration
    QVector<double> m_samples;
    int m_strokeCount = 0;
    PressureFitResult m_fit;
    double m_strength = 1.0;
    int m_step = 0; // Of "Calibrate": 1 press lightly, 2 press hard
    double m_light = 0;
    double m_threshold = 0;
    QLabel *m_readout = nullptr;
    QCheckBox *m_ownCurve = nullptr;
    QSlider *m_thresholdSlider = nullptr;
    QLabel *m_thresholdLabel = nullptr;
    QPushButton *m_calibrate = nullptr;
    void showDevice();
    void deviceChanged(const QString &name);

    ResponseCurveEditor *m_editor = nullptr;
    PressureTestArea *m_test = nullptr;
    QLabel *m_name = nullptr;
    QLabel *m_status = nullptr;
    QLabel *m_strengthLabel = nullptr;
    QSlider *m_slider = nullptr;
    QPushButton *m_clearSamples = nullptr;
    QVector<QPushButton *> m_presetButtons;
};

} // namespace wp
