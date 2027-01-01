// Numbers for the big synthetic recording. Only runs with WP_BENCH=<folder>.
#include "RecordBench.h"

#include "agent/Dataset.h"
#include "agent/replay/Player.h"
#include "io/ProjectIO.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QTest>

using namespace wp;
using namespace wp::agent;

class Bench : public QObject {
    Q_OBJECT
private slots:
    void numbers()
    {
        const QString dir = qEnvironmentVariable("WP_BENCH");
        if (dir.isEmpty())
            QSKIP("set WP_BENCH to a folder to measure");
        const QString path = dir + "/bench.db";
        QElapsedTimer clock;
        clock.start();
        if (!QFile::exists(path)) {
            Document doc;
            doc.resetScene(wptest::benchScene());
            const int n = wptest::recordBench(path, doc, 200000);
            qInfo("recorded %d steps in %.1f s", n, clock.elapsed() / 1000.);
        }
        qInfo("file %.0f MB", QFileInfo(path).size() / 1e6);
        Store store(path, false);
        {
            Player player(path);
            QVector<StepInfo> steps;
            Shot shown;
            connect(&player, &Player::opened, this, [&](const auto &s) { steps = s; });
            connect(&player, &Player::shot, this, [&](const Shot &s) { shown = s; });
            QImage preview;
            connect(&player, &Player::preview, this, [&](const QImage &p) { preview = p; });
            clock.restart();
            QTRY_VERIFY_WITH_TIMEOUT(!preview.isNull(), 20000);
            qInfo("player: first picture on screen %lld ms", clock.elapsed());
            QTRY_VERIFY_WITH_TIMEOUT(!steps.isEmpty(), 20000);
            qInfo("player: index of %d steps %lld ms", int(steps.size()), clock.elapsed());
            const QSize size(700, 900);
            const auto seek = [&](int n) {
                QElapsedTimer t;
                t.start();
                player.show(n, size);
                while (shown.step != n && t.elapsed() < 30000)
                    QCoreApplication::processEvents(QEventLoop::WaitForMoreEvents, 5);
                return t.elapsed();
            };
            qInfo("player: seek to the middle right after opening %lld ms", seek(steps.size() / 2));
            QTest::qWait(8000); // The states are remembered meanwhile
            QStringList times;
            qint64 worst = 0;
            for (int i : { 1, 7, 3, 9, 2, 8, 5, 10, 4, 6 }) {
                const auto ms = seek(std::max(1, int(steps.size()) * i / 10 - 13));
                worst = std::max(worst, ms);
                times << QString::number(ms);
            }
            qInfo("player: seeks %s ms, worst %lld ms", qPrintable(times.join(' ')), worst);
            // Playing all of it in one minute: pictures shown in five seconds.
            const Playtime time(steps, true);
            const double speed = time.speedFor(60);
            seek(1);
            int pictures = 0;
            connect(&player, &Player::shot, this, [&] { ++pictures; });
            QElapsedTimer play;
            play.start();
            int last = 0;
            while (play.elapsed() < 5000) {
                const int n = time.stepAt(play.elapsed() * speed);
                if (n != last)
                    player.show(last = n, size);
                QCoreApplication::processEvents(QEventLoop::WaitForMoreEvents, 10);
            }
            qInfo("player: length %.0f s without waiting, speed %.1f, %.1f pictures a second, behind %d steps",
                time.length() / 1000., speed, pictures / 5.0, last - shown.step);
        }
        const QString out = dir + "/dataset";
        QDir(out).removeRecursively();
        clock.restart();
        DatasetResult result;
        QVERIFY2(exportDataset(store, out, "bench", 3, {}, &result), qPrintable(result.error));
        qInfo("dataset export %lld ms", clock.elapsed());
        QDir(out).removeRecursively();
    }
};
QTEST_MAIN(Bench)
#include "tst_record_bench.moc"
