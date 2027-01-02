#include "app/CommandRegistry.h"
#include "core/Document.h"
#include "io/export/BackgroundExport.h"

#include <QApplication>
#include <QComboBox>
#include <QDialog>
#include <QLineEdit>
#include <QPushButton>
#include <QSettings>
#include <QSpinBox>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>

#include <algorithm>
#include <cmath>

using namespace wp;
using namespace wp::io;

class ExportPresetsTest : public QObject {
    Q_OBJECT
    QTemporaryDir prefs;

private slots:
    void initTestCase()
    {
        QVERIFY(prefs.isValid());
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, prefs.path());
    }

    void persistence()
    {
        Document d;
        const QString name = QStringLiteral("確認 / draft");
        const QString text = QStringLiteral("© Studio");
        for (bool save : { true, false }) {
            bool visited = false;
            QTimer::singleShot(0, &d, [&] {
                auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
                QVERIFY(dialog);
                QTimer::singleShot(0, dialog, &QDialog::reject);
                auto *names = dialog->findChild<QComboBox *>("exportPreset");
                auto *format = dialog->findChild<QComboBox *>("exportFormat");
                auto *mark = dialog->findChild<QLineEdit *>("watermarkText");
                auto *opacity = dialog->findChild<QSpinBox *>("watermarkOpacity");
                auto *button = dialog->findChild<QPushButton *>("saveExportPreset");
                QVERIFY(names && format && mark && opacity && button);
                const auto webp = exportFormatName(ExportFormat::SingleWebp);
                if (save) {
                    names->setEditText(name);
                    format->setCurrentText(webp);
                    mark->setText(text);
                    opacity->setValue(37);
                    button->click();
                } else {
                    QVERIFY(mark->text().isEmpty());
                    const int index = names->findText(name);
                    QVERIFY(index >= 0);
                    names->setCurrentIndex(index);
                    names->activated(index);
                    QCOMPARE(format->currentText(), webp);
                    QCOMPARE(mark->text(), text);
                    QCOMPARE(opacity->value(), 37);
                }
                visited = true;
            });
            for (const auto &command : CommandRegistry::commands())
                if (command.id == (save ? "file.export" : "file.exportFrame"))
                    command.run(AppContext { &d });
            QVERIFY(visited);
            QSettings disk(QSettings::IniFormat, QSettings::UserScope, "qsynk", "WiderPro");
            disk.sync();
            const auto preset = disk.value("export/presetsV1").toMap().value(name).toMap();
            QCOMPARE(preset.value("text").toString(), text);
            QVERIFY(!preset.contains("path"));
        }
    }

    void placement()
    {
        Document d;
        d.setSceneSettings(400, 240, 24, 1, Qt::white);
        auto *layer = d.currentLayer();
        d.createDrawing(layer->uid, 0);
        auto &b = layer->drawingAt(0)->layer(ArtLayer::Colour).bitmap;
        b.origin = { -4, -4 };
        b.setImage(QImage(8, 8, QImage::Format_ARGB32_Premultiplied));
        b.edit().fill(Qt::red);
        const QImage original = b.image().copy();
        ExportSettings s;
        s.transparent = true;
        s.format = ExportFormat::SinglePng;
        s.path = prefs.filePath("sample.png");
        const auto clean = renderExportFrame(d.scene(), s, 0);
        const auto key = exportFingerprint(d.scene(), s);
        s.watermark.text = "TEST";
        const QRect regions[] = { { 0, 0, 150, 60 }, { 250, 0, 150, 60 }, { 125, 90, 150, 60 },
            { 0, 180, 150, 60 }, { 250, 180, 150, 60 } };
        for (int i = 0; i < 5; ++i) {
            s.watermark.position = MarkPosition(i);
            QVERIFY(exportFingerprint(d.scene(), s) != key);
            for (int opacity : { 0, 50, 100 }) {
                s.watermark.opacity = opacity;
                QString error;
                QVERIFY2(exportScene(d.scene(), s, {}, &error), qPrintable(error));
                const QImage result(s.path);
                QCOMPARE(result.size(), clean.size());
                int peak = 0;
                for (int y = 0; y < result.height(); ++y)
                    for (int x = 0; x < result.width(); ++x) {
                        if (result.pixel(x, y) == clean.pixel(x, y))
                            continue;
                        QVERIFY(regions[i].contains(x, y));
                        if (!qAlpha(clean.pixel(x, y)))
                            peak = std::max(peak, qAlpha(result.pixel(x, y)));
                    }
                QVERIFY(std::abs(peak - qRound(255 * opacity / 100.)) <= 1);
                QCOMPARE(b.image(), original);
            }
        }
        s.format = ExportFormat::PngSequence16;
        s.watermark.color = Qt::white;
        std::atomic<bool> cancel { false };
        const auto outcome = runChunkedExport(d.scene(), s, 1, cancel, {});
        QVERIFY2(outcome.ok, qPrintable(outcome.error));
        const QImage marked(sequenceFileName(s.path, 0, "png"));
        QCOMPARE(marked.depth(), 64);
        int count = 0;
        for (int y = 180; y < 240; ++y)
            for (int x = 250; x < 400; ++x)
                if (marked.pixelColor(x, y) == QColor(Qt::white))
                    ++count;
        QVERIFY(count > 0);
        QCOMPARE(b.image(), original);
        s.watermark = {};
        QCOMPARE(renderExportFrame(d.scene(), s, 0), clean);
    }
};

QTEST_MAIN(ExportPresetsTest)
#include "tst_export_presets.moc"
