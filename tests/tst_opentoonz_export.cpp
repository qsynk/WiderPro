#include "core/Document.h"
#include "io/opentoonz/OpenToonzExport.h"
#include "io/opentoonz/OpenToonzImport.h"

#include <QTemporaryDir>
#include <QTest>
using namespace wp;
class TnzTest : public QObject {
    Q_OBJECT
private slots:
    void scene()
    {
        QTemporaryDir tmp;
        QString path = tmp.filePath("shot");
        Document doc;
        auto &s = doc.scene();
        s.width = 64;
        s.height = 32;
        s.fps = 23.976;
        s.setFrameCount(5);
        auto *l = s.drawingLayers().first();
        auto name = doc.createDrawing(l->uid, 0);
        doc.setExposure(l->uid, { name, name, "", name, "" }, "test");
        l->name = "A <> /";
        l->visible = false;
        l->transform.channels[0].setBaseValue(5);
        auto &b = l->drawingAt(0)->art[0].bitmap;
        b.setImage(QImage(5, 5, QImage::Format_ARGB32_Premultiplied));
        b.edit().fill(Qt::red);
        QVERIFY(!io::exportOpenToonz(s, path, [](int n, int) { return n < 2; }).isEmpty());
        QVERIFY(!QFileInfo::exists(path));
        auto err = io::exportOpenToonz(s, path);
        QVERIFY2(err.isEmpty(), qPrintable(err));
        QVERIFY(!io::exportOpenToonz(s, path).isEmpty());
        QFile file(path + "/scene.tnz");
        QVERIFY(file.open(QIODevice::ReadOnly));
        auto bytes = file.readAll();
        QVERIFY(bytes.contains("<status>3</status>"));
        io::OtzScene parsed;
        QVERIFY2(io::parseTnz(bytes, &parsed, &err), qPrintable(err));
        QCOMPARE(parsed.fps, s.fps);
        QCOMPARE(parsed.width, 64);
        QCOMPARE(parsed.columns.size(), 1);
        auto runs = parsed.columns.first().runs;
        QCOMPARE(runs.size(), 4);
        QCOMPARE(runs[0].count, 2);
        QCOMPARE(runs[1].row, 2);
        QCOMPARE(runs.last().row, 4);
        auto images = io::findLevelFiles(parsed.levels.first().path, file.fileName());
        QCOMPARE(images.size(), 4);
        QCOMPARE(QImage(images[1]).pixelColor(38, 17), QColor(Qt::red));
        QCOMPARE(QImage(images[2]).pixelColor(38, 17).alpha(), 0);
        l->visible = true;
        if (qEnvironmentVariableIsSet("WP_DUMP_DIR"))
            QVERIFY(io::exportOpenToonz(s, qEnvironmentVariable("WP_DUMP_DIR") + "/tnz").isEmpty());
        s.fps = 0;
        QVERIFY(!io::exportOpenToonz(s, tmp.filePath("invalid")).isEmpty());
    }
};
QTEST_MAIN(TnzTest)
#include "tst_opentoonz_export.moc"
