#include "app/Preferences.h"
#include "app/prefs/PreferencesDialog.h"
#include "io/export/VideoEncoding.h"
#include "render/gpu/Presentation.h"

#include <QCheckBox>
#include <QComboBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QTemporaryDir>
#include <QTest>
using namespace wp;
class TestGpuSettings : public QObject {
    Q_OBJECT
    QTemporaryDir dir;
private slots:
    void preferences()
    {
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, dir.path());
        auto *p = Preferences::instance();
        p->setValue("performance/api", "invalid");
        p->setValue("performance/frameMiB", -1);
        p->setValue("performance/textureMiB", 5000000);
        p->setValue("performance/codec", "unsupported");
        QCOMPARE(gpu::Options::load().api, QString("Auto"));
        QCOMPARE(gpu::Options::load().textureMiB, 0);
        QCOMPARE(gpu::Options::load().frameMiB, 0); // By the computer's memory
        QCOMPARE(io::VideoChoice::load().codec, QString("h264"));
        PreferencesDialog dlg;
        dlg.showPage(PreferencesDialog::Performance);
        QVERIFY(!dlg.findChild<QPlainTextEdit *>("gpuDiagnostics")->toPlainText().isEmpty());
        dlg.findChild<QSpinBox *>("frameMiB")->setValue(320);
        dlg.findChild<QCheckBox *>("autoBudget")->click();
        dlg.findChild<QSpinBox *>("textureMiB")->setValue(128);
        dlg.findChild<QCheckBox *>("gpuEnabled")->click();
        dlg.findChild<QComboBox *>("mp4Codec")->setCurrentIndex(2);
        dlg.findChild<QCheckBox *>("hardwareEncoding")->click();
        QCOMPARE(gpu::Options::load().frameMiB, 320);
        QCOMPARE(gpu::Options::load().textureMiB, 128);
        QVERIFY(!gpu::Options::load().enabled);
        QCOMPARE(io::VideoChoice::load().codec, QString("av1"));
        QVERIFY(io::VideoChoice::load().hardware);
        qputenv("WIDERPRO_CPU_ONLY", "1");
        QVERIFY(!io::VideoChoice::load().hardware);
        qunsetenv("WIDERPRO_CPU_ONLY");
        for (auto *button : dlg.findChildren<QPushButton *>())
            if (button->text() == "Reset Defaults")
                button->click();
        QCOMPARE(gpu::Options::load().frameMiB, 0); // By the computer's memory
        QVERIFY(gpu::Options::load().enabled);
        QVERIFY(!io::VideoChoice::load().hardware);
    }
};
QTEST_MAIN(TestGpuSettings)
#include "tst_gpu_settings.moc"
