// Drawn rain, fire, smoke and water: the same for any order of frames and any
// thread, kept in the project, and quick enough to play.

#include "PerfSupport.h"

#include "app/NatureCommands.h"
#include "core/Document.h"
#include "core/Scene.h"
#include "io/ProjectIO.h"
#include "render/Nature.h"

#include <QElapsedTimer>
#include <QImage>
#include <QPainter>
#include <QTemporaryDir>
#include <QThreadPool>
#include <QtConcurrent>
#include <QtTest>

using namespace wp;

class TestNature : public QObject {
    Q_OBJECT

    static QImage picture(const GeneratorSettings &g, int frame, QSize camera, QSize size)
    {
        QImage image(size, QImage::Format_ARGB32_Premultiplied);
        // A dusk sky for what is light, a pale day for what is dark.
        const QString id = g.params.value("nature").toString();
        const bool pale = id == "dust" || id == "chimney";
        image.fill(pale ? QColor(214, 228, 240) : QColor(44, 54, 84));
        QPainter p(&image);
        p.translate(size.width() / 2.0, size.height() / 2.0);
        p.scale(double(size.width()) / camera.width(), double(size.height()) / camera.height());
        drawNature(p, g, frame, 24, camera);
        return image;
    }

private slots:
    void sameInAnyOrderAndOnAnyThread()
    {
        for (const NatureKind &k : natureKinds()) {
            GeneratorSettings g = natureSettings(k.id);
            g.params["seed"] = 5;
            QVector<int> frames { 40, 2, 18, 0, 30 };
            QVector<QImage> once;
            for (int f : std::as_const(frames))
                once << picture(g, f, { 640, 360 }, { 640, 360 });
            g.params["seed"] = 6; // Out of the store
            picture(g, 0, { 640, 360 }, { 64, 36 });
            g.params["seed"] = 5;
            QThreadPool pool;
            pool.setMaxThreadCount(4);
            const auto again = QtConcurrent::blockingMapped<QVector<QImage>>(&pool, frames,
                std::function<QImage(int)>([&g](int f) { return picture(g, f, { 640, 360 }, { 640, 360 }); }));
            for (int i = 0; i < frames.size(); ++i)
                QCOMPARE(again[i], once[i]);
            QVERIFY2(!natureShapes(g, 30, 24, { 640, 360 }).isEmpty(), k.id);
        }
    }

    void aFrameAtFullSizeIsQuick()
    {
        for (const NatureKind &k : natureKinds()) {
            const GeneratorSettings g = natureSettings(k.id);
            QElapsedTimer clock;
            clock.start();
            for (int f = 100; f < 120; f += 2)
                picture(g, f, { 1920, 1080 }, { 1920, 1080 });
            const double ms = clock.nsecsElapsed() / 1e7;
            QElapsedTimer only;
            only.start();
            for (int f = 200; f < 220; f += 2)
                natureShapes(g, f, 24, { 1920, 1080 });
            qInfo("%s: %.1f ms a frame, shapes %.1f ms", k.id, ms, only.nsecsElapsed() / 1e7);
            QVERIFY2(ms < wptest::perfLimitMs(90), k.id);
        }
    }

    void itIsKeptAndTurnsIntoDrawings()
    {
        Document doc;
        const Uid uid = addNature(doc, "campfire");
        QVERIFY(uid);
        QTemporaryDir dir;
        const QString path = dir.filePath("fire.wpro");
        QString why;
        QVERIFY2(io::saveScene(doc.scene(), path, &why), qPrintable(why));
        const auto read = io::loadScene(path, &why);
        QVERIFY2(read, qPrintable(why));
        const Layer *l = read->findLayer(uid);
        QVERIFY(l && l->generator.type == GeneratorSettings::Type::Nature);
        QCOMPARE(l->generator.params.value("nature").toString(), QString("campfire"));
        AppContext ctx;
        ctx.doc = &doc;
        Uid made = 0;
        natureToDrawings(ctx, uid, 0, 5, true, [&](Uid u) { made = u; });
        const Layer *drawn = doc.scene().findLayer(made);
        QVERIFY(drawn);
        QCOMPARE(int(drawn->drawings.size()), 3); // On twos
        doc.undoStack()->undo();
        QVERIFY(!doc.scene().findLayer(made));
        QVERIFY(doc.scene().findLayer(uid)->visible);
    }

    // WP_SHEET=folder writes six drawings of each ready one, to be looked at.
    void contactSheet()
    {
        const QString folder = qEnvironmentVariable("WP_SHEET");
        if (folder.isEmpty())
            QSKIP("set WP_SHEET to write it");
        const QSize cell(320, 180);
        const auto &kinds = natureKinds();
        for (int half = 0; half < 2; ++half) {
            QImage sheet(cell.width() * 6, cell.height() * 8, QImage::Format_ARGB32_Premultiplied);
            QPainter p(&sheet);
            for (int row = 0; row < 8; ++row) {
                const GeneratorSettings g = natureSettings(kinds[half * 8 + row].id);
                for (int i = 0; i < 6; ++i) {
                    p.drawImage(i * cell.width(), row * cell.height(), picture(g, 48 + i * 2, { 960, 540 }, cell));
                    p.setPen(Qt::red);
                    p.drawRect(i * cell.width(), row * cell.height(), cell.width(), cell.height());
                }
            }
            p.end();
            sheet.save(folder + QStringLiteral("/sheet%1.png").arg(half + 1));
        }
    }
};

QTEST_MAIN(TestNature)
#include "tst_nature.moc"
