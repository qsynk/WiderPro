#include "app/Preferences.h"
#include "app/pen/PenEventMapping.h"
#include "app/pen/PenPressureDialog.h"
#include "app/pen/PressureCalibration.h"
#include "app/pen/PressureTestArea.h"
#include "widgets/ResponseCurveEditor.h"

#include <QSignalSpy>
#include <QTemporaryDir>
#include <memory>
#include <QTest>

#include <cmath>
#include <limits>
#include <random>

using namespace wp;

namespace {

// n samples of a clipped normal distribution around `mean`.
QVector<double> gaussian(double mean, double sd, int n, unsigned seed = 7)
{
    std::mt19937 gen(seed);
    std::normal_distribution<double> d(mean, sd);
    QVector<double> v;
    for (int i = 0; i < n; ++i)
        v.push_back(std::clamp(d(gen), 0.01, 1.0));
    return v;
}

bool monotone(const ResponseCurve &c)
{
    double prev = -1;
    for (int i = 0; i <= 200; ++i) {
        const double y = c.map(i / 200.0);
        if (y < prev - 1e-9 || y < -1e-9 || y > 1 + 1e-9)
            return false;
        prev = y;
    }
    return true;
}

} // namespace

class PenInputTest : public QObject {
    Q_OBJECT

private:
    std::unique_ptr<QTemporaryDir> m_settingsDir; // Freed with the test object

private slots:
    void initTestCase()
    {
        m_settingsDir.reset(new QTemporaryDir);
        auto *dir = m_settingsDir.get();
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, dir->path());
    }

    // ---- Preferences ----------------------------------------------------------
    void migratesOldBezierKeys()
    {
        Preferences *p = Preferences::instance();
        p->settings().remove("pen/pressureCurve");
        p->settings().setValue("pen/pressureC1", QPointF(0.15, 0.45));
        p->settings().setValue("pen/pressureC2", QPointF(0.5, 0.9));
        QVERIFY(p->migrateLegacyPressure());
        QVERIFY(!p->settings().contains("pen/pressureC1"));
        QVERIFY(!p->settings().contains("pen/pressureC2"));
        QVERIFY(p->settings().contains("pen/pressureCurve"));
        QVERIFY(!p->migrateLegacyPressure()); // Once
        // The feel is kept: the Soft preset is that very Bezier.
        const ResponseCurve soft = pressurePresetCurve(PressurePreset::Soft);
        for (double x : { 0.1, 0.3, 0.5, 0.8 })
            QVERIFY(qAbs(p->mapPressure(x) - soft.map(x)) < 1e-6);
        QVERIFY(p->mapPressure(0.3) > 0.4);
        QCOMPARE(pressureCurveName(p->pressureCurve()), QStringLiteral("Soft"));
    }

    void migrationDoesNotOverwriteNewCurve()
    {
        Preferences *p = Preferences::instance();
        p->setPressureCurve(ResponseCurve::linear());
        p->settings().setValue("pen/pressureC1", QPointF(0.9, 0.0));
        QVERIFY(p->migrateLegacyPressure());
        QVERIFY(p->pressureCurve().isLinear());
        QVERIFY(!p->settings().contains("pen/pressureC1"));
    }

    void mapPressureUsesCurveAndCacheFollowsChanges()
    {
        Preferences *p = Preferences::instance();
        p->setPressureCurve(ResponseCurve::linear());
        QVERIFY(qAbs(p->mapPressure(0.5) - 0.5) < 1e-9);
        QSignalSpy spy(p, &Preferences::changed);
        const ResponseCurve firm({ { 0, 0 }, { 0.5, 0.2 }, { 1, 1 } });
        p->setPressureCurve(firm);
        QVERIFY(spy.count() >= 1);
        QVERIFY(qAbs(p->mapPressure(0.5) - 0.2) < 1e-9);
        QCOMPARE(p->pressureCurve(), firm);
        // Garbage in: clamped, never NaN.
        QCOMPARE(p->mapPressure(std::numeric_limits<double>::quiet_NaN()), 0.0);
        QCOMPARE(p->mapPressure(-3), 0.0);
        QVERIFY(qAbs(p->mapPressure(7) - 1.0) < 1e-9);
        p->setPressureCurve(ResponseCurve::linear());
        QVERIFY(qAbs(p->mapPressure(0.5) - 0.5) < 1e-9);
    }

    void curveSurvivesJsonRoundTrip()
    {
        Preferences *p = Preferences::instance();
        const ResponseCurve c({ { 0, 0 }, { 0.2, 0.08 }, { 0.5, 0.5 }, { 0.9, 1 }, { 1, 1 } });
        p->setPressureCurve(c);
        p->settings().sync();
        QCOMPARE(p->pressureCurve(), c);
        p->setPressureCurve(ResponseCurve::linear());
    }

    // ---- Calibration -------------------------------------------------------------
    void lightHandedUser()
    {
        const auto r = fitPressureCurve(gaussian(0.2, 0.06, 400));
        QVERIFY(r.ok());
        QVERIFY(monotone(r.curve));
        QVERIFY(qAbs(r.curve.map(r.light) - 0.08) < 0.02);
        QVERIFY(qAbs(r.curve.map(r.typical) - 0.5) < 0.04);
        QVERIFY(qAbs(r.curve.map(r.heavy) - 1.0) < 0.02);
        // Their usual pressure now reaches the middle of the range.
        QVERIFY(r.curve.map(0.2) > 0.35);
        QVERIFY(qAbs(r.curve.map(1.0) - 1.0) < 1e-9);
    }

    void heavyHandedUser()
    {
        const auto r = fitPressureCurve(gaussian(0.8, 0.07, 400));
        QVERIFY(r.ok());
        QVERIFY(monotone(r.curve));
        QVERIFY(r.curve.map(0.8) < 0.65);
        QVERIFY(qAbs(r.curve.map(r.heavy) - 1.0) < 0.02);
        QVERIFY(qAbs(r.curve.map(r.light) - 0.08) < 0.02);
        // Flat after the heavy point.
        QVERIFY(qAbs(r.curve.map(1.0) - 1.0) < 1e-9);
        QVERIFY(qAbs(r.curve.map((r.heavy + 1) / 2) - 1.0) < 0.01);
    }

    void fewSamplesAreRefused()
    {
        const auto r = fitPressureCurve({ 0.2, 0.5, 0.9 });
        QVERIFY(!r.ok());
        QCOMPARE(r.status, PressureFitResult::Status::TooFewSamples);
        QVERIFY(r.curve.isLinear());
        QVERIFY(!fitPressureCurve({}).ok());
    }

    void constantPressureIsRefused()
    {
        QVector<double> s(300, 0.6);
        const auto r = fitPressureCurve(s);
        QCOMPARE(r.status, PressureFitResult::Status::ConstantPressure);
        QVERIFY(r.curve.isLinear());
        // Tiny jitter is still "constant".
        s = gaussian(0.6, 0.005, 300);
        QCOMPARE(fitPressureCurve(s).status, PressureFitResult::Status::ConstantPressure);
    }

    void noisyDataStaysMonotone()
    {
        for (unsigned seed = 1; seed <= 20; ++seed) {
            std::mt19937 gen(seed);
            std::uniform_real_distribution<double> u(0.0, 1.0);
            QVector<double> s;
            for (int i = 0; i < 200; ++i)
                s.push_back(u(gen));
            const auto r = fitPressureCurve(s);
            QVERIFY(r.ok());
            QVERIFY(monotone(r.curve));
            QVERIFY(r.light < r.typical && r.typical < r.heavy);
        }
    }

    void nanAndOutOfRangeValuesAreIgnored()
    {
        QVector<double> s = gaussian(0.4, 0.1, 200);
        const auto clean = fitPressureCurve(s);
        s << std::numeric_limits<double>::quiet_NaN() << std::numeric_limits<double>::infinity()
          << -std::numeric_limits<double>::infinity() << 0.0 << 0.0 << 0.0;
        const auto dirty = fitPressureCurve(s);
        QVERIFY(dirty.ok());
        QCOMPARE(dirty.sampleCount, clean.sampleCount);
        QVERIFY(monotone(dirty.curve));
        // 5.0 and -2 clamp to 1 and 0 (dropped).
        QCOMPARE(sanitizePressureSamples({ 5.0, -2.0, 0.5 }), (QVector<double> { 1.0, 0.5 }));
        // Only garbage.
        QVERIFY(!fitPressureCurve(QVector<double>(100, std::nan(""))).ok());
    }

    void saturatedPenReachingOne()
    {
        QVector<double> s = gaussian(0.97, 0.03, 300);
        const auto r = fitPressureCurve(s);
        if (r.ok())
            QVERIFY(monotone(r.curve));
    }

    void trimAndHistogram()
    {
        QVector<double> stroke;
        for (int i = 0; i < 10; ++i)
            stroke << 0.1 * (i + 1);
        const QVector<double> t = trimStrokeSamples(stroke, 3);
        QCOMPARE(t.size(), 4);
        QCOMPARE(t.first(), stroke[3]);
        QCOMPARE(t.last(), stroke[6]);
        QVERIFY(trimStrokeSamples({ 0.5, 0.5, 0.5, 0.5, 0.5, 0.5 }, 3).isEmpty());
        const QVector<double> h = pressureHistogram({ 0.01, 0.02, 0.99, 1.0 }, 10);
        QCOMPARE(h.size(), 10);
        QCOMPARE(h[0], 2.0);
        QCOMPARE(h[9], 2.0);
    }

    void percentile()
    {
        QCOMPARE(pressurePercentile({}, 0.5), 0.0);
        QCOMPARE(pressurePercentile({ 0.3 }, 0.9), 0.3);
        QVERIFY(qAbs(pressurePercentile({ 1, 0, 0.5 }, 0.5) - 0.5) < 1e-12);
        QVERIFY(qAbs(pressurePercentile({ 0, 1 }, 0.25) - 0.25) < 1e-12);
    }

    void blendEndsAndMiddle()
    {
        const ResponseCurve a = ResponseCurve::linear();
        const auto fit = fitPressureCurve(gaussian(0.25, 0.06, 300));
        QVERIFY(fit.ok());
        QCOMPARE(blendResponseCurves(a, fit.curve, 0.0), a);
        QCOMPARE(blendResponseCurves(a, fit.curve, 1.0), fit.curve);
        const ResponseCurve mid = blendResponseCurves(a, fit.curve, 0.5);
        QVERIFY(monotone(mid));
        const double x = fit.typical;
        const double expect = 0.5 * a.map(x) + 0.5 * fit.curve.map(x);
        QVERIFY(qAbs(mid.map(x) - expect) < 0.02);
        QCOMPARE(blendResponseCurves(a, fit.curve, std::nan("")), a);
    }

    // ---- Dialog logic -------------------------------------------------------------
    void dialogCancelKeepsOldCurveAndOkStoresIt()
    {
        Preferences *p = Preferences::instance();
        p->setPressureCurve(ResponseCurve::linear());
        {
            PenPressureDialog dlg;
            QCOMPARE(dlg.curve(), ResponseCurve::linear());
            dlg.setCurve(pressurePresetCurve(PressurePreset::Firm));
            QCOMPARE(dlg.editor()->curve(), pressurePresetCurve(PressurePreset::Firm));
            dlg.reject();
            QVERIFY(p->pressureCurve().isLinear());
        }
        {
            PenPressureDialog dlg;
            dlg.setCurve(pressurePresetCurve(PressurePreset::Soft));
            QVERIFY(p->pressureCurve().isLinear()); // Not live
            dlg.accept();
            QCOMPARE(p->pressureCurve(), pressurePresetCurve(PressurePreset::Soft));
        }
        p->setPressureCurve(ResponseCurve::linear());
    }

    void dialogResetGoesLinearAndClearsSamples()
    {
        Preferences::instance()->setPressureCurve(pressurePresetCurve(PressurePreset::Firm));
        PenPressureDialog dlg;
        QCOMPARE(dlg.curve(), pressurePresetCurve(PressurePreset::Firm));
        dlg.addCalibrationStroke(gaussian(0.3, 0.08, 120));
        QVERIFY(dlg.calibrationSampleCount() > 0);
        dlg.reset();
        QVERIFY(dlg.curve().isLinear());
        QCOMPARE(dlg.calibrationSampleCount(), 0);
        QCOMPARE(dlg.calibrationStrokeCount(), 0);
        dlg.reject();
        QCOMPARE(Preferences::instance()->pressureCurve(),
            pressurePresetCurve(PressurePreset::Firm));
        Preferences::instance()->setPressureCurve(ResponseCurve::linear());
    }

    void dialogAdjustByDrawingFitsAndBlends()
    {
        Preferences::instance()->setPressureCurve(ResponseCurve::linear());
        PenPressureDialog dlg;
        // A few short strokes are not enough yet; the curve stays.
        dlg.addCalibrationStroke(gaussian(0.2, 0.06, 12));
        QVERIFY(!dlg.fit().ok());
        QVERIFY(dlg.curve().isLinear());
        for (unsigned i = 0; i < 6; ++i)
            dlg.addCalibrationStroke(gaussian(0.2, 0.06, 80, 10 + i));
        QVERIFY(dlg.fit().ok());
        QCOMPARE(dlg.calibrationStrokeCount(), 7);
        QVERIFY(dlg.curve().map(0.2) > 0.35); // Fitted
        // Edge samples were trimmed: 12 -> 6, 80 -> 74.
        QCOMPARE(dlg.calibrationSampleCount(), 6 + 6 * 74);
        const double full = dlg.curve().map(0.2);
        dlg.setStrength(0.0);
        QVERIFY(dlg.curve().isLinear());
        dlg.setStrength(0.5);
        const double half = dlg.curve().map(0.2);
        QVERIFY(half > 0.2 && half < full);
        dlg.setStrength(1.0);
        QVERIFY(qAbs(dlg.curve().map(0.2) - full) < 1e-9);
        // Garbage strokes are ignored; clearing returns to the previous curve.
        dlg.addCalibrationStroke({ std::nan(""), 2.0 });
        QCOMPARE(dlg.calibrationStrokeCount(), 7);
        dlg.clearCalibration();
        QVERIFY(dlg.curve().isLinear());
        QCOMPARE(dlg.calibrationSampleCount(), 0);
    }

    void dialogCalibrationBlendsFromChosenPreset()
    {
        Preferences::instance()->setPressureCurve(ResponseCurve::linear());
        PenPressureDialog dlg;
        dlg.setCurve(pressurePresetCurve(PressurePreset::Firm));
        dlg.addCalibrationStroke(gaussian(0.7, 0.08, 400));
        QVERIFY(dlg.fit().ok());
        dlg.setStrength(0.0);
        QCOMPARE(dlg.curve(), pressurePresetCurve(PressurePreset::Firm));
    }

    void testAreaReportsTabletStrokesOnly()
    {
        PressureTestArea area;
        area.resize(200, 120);
        QSignalSpy finished(&area, &PressureTestArea::strokeFinished);
        QTest::mousePress(&area, Qt::LeftButton, {}, QPoint(10, 10));
        QTest::mouseMove(&area, QPoint(30, 30));
        QTest::mouseRelease(&area, Qt::LeftButton, {}, QPoint(30, 30));
        QCOMPARE(area.strokeCount(), 1);
        QCOMPARE(finished.count(), 0); // The mouse has no pressure to calibrate
    }

    // ---- ToolEvent mapping -----------------------------------------------------------
    void tabletEventFillsToolEvent()
    {
        const QPointingDevice *dev = QPointingDevice::primaryPointingDevice();
        QTabletEvent te(QEvent::TabletMove, dev, QPointF(5, 6), QPointF(105, 106), 0.5, 20.0f,
            -30.0f, 0.0f, 45.0f, 0.0f, Qt::NoModifier, Qt::NoButton, Qt::NoButton);
        te.setTimestamp(12345);
        ToolEvent e;
        applyTabletToToolEvent(e, te, 0.25);
        QVERIFY(e.isTablet);
        QCOMPARE(e.rawPressure, 0.5f);
        QCOMPARE(e.pressure, 0.25f);
        QCOMPARE(e.tiltX, 20.0f);
        QCOMPARE(e.tiltY, -30.0f);
        QCOMPARE(e.rotation, 45.0f);
        QCOMPARE(e.timestampMs, qint64(12345));
        QVERIFY(!e.isEraserTip);
    }

    void penWithoutTiltReportsZero()
    {
        const QPointingDevice *dev = QPointingDevice::primaryPointingDevice();
        QTabletEvent te(QEvent::TabletPress, dev, QPointF(), QPointF(), 1.0, 0.0f, 0.0f, 0.0f,
            0.0f, 0.0f, Qt::NoModifier, Qt::LeftButton, Qt::LeftButton);
        ToolEvent e;
        applyTabletToToolEvent(e, te, 1.0);
        QCOMPARE(e.tiltX, 0.0f);
        QCOMPARE(e.tiltY, 0.0f);
        QCOMPARE(e.rotation, 0.0f);
    }
};

QTEST_MAIN(PenInputTest)
#include "tst_pen_input.moc"
