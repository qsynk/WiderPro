#include "core/Document.h"
#include "io/svg/SvgExport.h"

#include <QFile>
#include <QPainter>
#include <QSvgRenderer>
#include <QTemporaryDir>
#include <QTest>
using namespace wp;
class SvgTest : public QObject {
    Q_OBJECT
private slots:
    void frame()
    {
        QTemporaryDir tmp;
        QString path = tmp.filePath("scene.svg");
        Document doc;
        auto &s = doc.scene();
        s.width = s.height = 100;
        auto *l = s.drawingLayers().first();
        doc.createDrawing(l->uid, 0);
        auto &a = l->drawingAt(0)->art[0];
        a.bitmap.setImage(QImage(2, 2, QImage::Format_ARGB32_Premultiplied));
        a.bitmap.edit().fill(Qt::blue);
        QVERIFY(!io::exportSvg(s, 0, path).isEmpty());
        FillRegion f;
        f.path.addRect(-5, -5, 10, 10);
        f.color = s.palettes.palettes.first().addSolid("red", Qt::red);
        a.fills.append(f);
        VectorStroke stroke;
        stroke.points = { { { -20, -20 } }, { { 10, -20 } } };
        stroke.color = f.color;
        a.strokes.append(stroke);
        l->transform.channels[0].setBaseValue(15);
        auto error = io::exportSvg(s, 0, path);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QSvgRenderer reader(path);
        QVERIFY(reader.isValid());
        QImage img(100, 100, QImage::Format_ARGB32_Premultiplied);
        img.fill(0);
        QPainter p(&img);
        reader.render(&p);
        p.end();
        QCOMPARE(img.pixelColor(65, 50), QColor(Qt::red));
        QVERIFY(img.pixelColor(60, 30).alpha() > 0);
        QCOMPARE(img.pixelColor(50, 50).alpha(), 0);
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        auto bytes = file.readAll();
        file.close();
        QVERIFY(!bytes.contains("<image"));
        if (qEnvironmentVariableIsSet("WP_DUMP_DIR"))
            QVERIFY(file.copy(qEnvironmentVariable("WP_DUMP_DIR") + "/frame.svg"));
        l->visible = false;
        QVERIFY(!io::exportSvg(s, 0, path).isEmpty());
        l->visible = true;
        QVERIFY(!io::exportSvg(s, 0, path, [](int, int) { return false; }).isEmpty());
        QVERIFY(!io::exportSvg(s, -1, path).isEmpty());
        QVERIFY(!io::exportSvg(s, 0, tmp.path()).isEmpty());
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), bytes);
        file.close();
        l->exposure.last().clear();
        l->playback.mode = CelPlayback::Mode::Reverse;
        QVERIFY(!io::exportSvg(s, 0, path).isEmpty());
        QVERIFY(io::exportSvg(s, s.frameCount - 1, path).isEmpty());
    }
};
QTEST_MAIN(SvgTest)
#include "tst_svg_export.moc"
