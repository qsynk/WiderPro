// Prints what saving and opening a large project costs. A small project by
// default; WP_BENCH_BIG=1 for the full size.

#include "LargeProject.h"
#include "io/ProjectContainer.h"

#include <QElapsedTimer>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QtTest>

using namespace wp;

class TestSaveBench : public QObject {
    Q_OBJECT

private slots:
    void measure()
    {
        wptest::LargeSpec spec;
        if (!qEnvironmentVariableIsSet("WP_BENCH_BIG")) {
            spec.layers = 2;
            spec.drawingsPerLayer = 20;
            spec.paths = 1600;
            spec.frames = 200;
        }
        auto scene = wptest::largeProject(spec);
        QTemporaryDir dir;
        const QString path = dir.filePath("large.wpro");
        QElapsedTimer t;
        t.start();
        auto copy = scene->snapshot();
        qInfo("snapshot          %9.1f ms", t.nsecsElapsed() / 1e6);
        QString error;
        io::SaveCache cache;
        io::SaveStats stats;
        const auto save = [&](const char *name) {
            wptest::resetPeakMemory();
            const double before = wptest::procMb("VmRSS");
            t.restart();
            QVERIFY2(io::saveProject(*copy, path, { &cache, false, &stats }, &error),
                qPrintable(error));
            qInfo("%-17s %9.1f ms, peak +%.0f MB (%d encoded, %d copied)", name,
                t.nsecsElapsed() / 1e6, wptest::procMb("VmHWM") - before, stats.encoded,
                stats.copied);
        };
        save("first save");
        qInfo("file size         %9.1f MB", QFileInfo(path).size() / 1e6);
        Drawing &changed = scene->drawingLayers().first()->drawings.begin()->second;
        changed.layer(ArtLayer::Line).strokes.first().width = 7;
        t.restart();
        copy = scene->snapshot();
        qInfo("snapshot          %9.1f ms", t.nsecsElapsed() / 1e6);
        save("one changed");
        // A copy to look at in the program.
        const QString keep = qEnvironmentVariable("WP_BENCH_OUT");
        if (!keep.isEmpty())
            QVERIFY(QFile::copy(path, keep));
        const QString old = qEnvironmentVariable("WP_BENCH_OLD");
        if (!old.isEmpty())
            QVERIFY(io::saveSceneText(*scene, old, &error));
        wptest::resetPeakMemory();
        const double before = wptest::procMb("VmRSS");
        t.restart();
        auto back = io::loadScene(path, &error);
        QVERIFY2(back, qPrintable(error));
        qInfo("load              %9.1f ms, peak +%.0f MB", t.nsecsElapsed() / 1e6,
            wptest::procMb("VmHWM") - before);
    }
};

QTEST_MAIN(TestSaveBench)
#include "tst_save_bench.moc"
