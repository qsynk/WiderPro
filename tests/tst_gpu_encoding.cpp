#include "io/export/ExportWriters.h"
#include "io/export/VideoEncoding.h"

#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>

using namespace wp::io;
class TestEncoding : public QObject {
    Q_OBJECT
    QImage frame(int index)
    {
        QImage img(128, 96, QImage::Format_ARGB32_Premultiplied);
        img.fill(index % 2 ? Qt::red : Qt::green);
        return img;
    }
private slots:
    void protectsOutput()
    {
        QTemporaryDir dir;
        QFile file(dir.filePath("film.mp4"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("old");
        file.close();
        const auto source = [this](int i) { return frame(i); };
        auto r = encodeMp4("missing-ffmpeg", file.fileName(), { 128, 96 }, 24, 2, { }, source);
        QVERIFY(!r.ok && !r.error.isEmpty());
        r = encodeMp4("missing-ffmpeg", file.fileName(), { 128, 96 }, 24, 2, { }, source, { },
            [] { return true; });
        QVERIFY(!r.ok && r.cancelled && r.error.isEmpty());
        if (!findFfmpeg().isEmpty()) {
            r = encodeMp4(findFfmpeg(), file.fileName(), { 128, 96 }, 24, 2, { }, source,
                [](int) { return false; });
            QVERIFY(!r.ok && r.cancelled);
        }
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), QByteArray("old"));
        QCOMPARE(QDir(dir.path()).entryList(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot),
            QStringList { "film.mp4" });
    }
#ifdef Q_OS_UNIX
    void retryAfterStartup()
    {
        if (QStandardPaths::findExecutable("ffmpeg").isEmpty())
            QSKIP("Requires ffmpeg on PATH");
        QTemporaryDir dir;
        QFile shim(dir.filePath("probe"));
        QVERIFY(shim.open(QIODevice::WriteOnly));
        // Simulate a successful NVENC startup followed by failure on the real job.
        shim.write(R"sh(#!/bin/sh
case "$*" in
    *-encoders*) echo ' V..... h264_nvenc'; exit 0 ;;
    *h264_nvenc*probe.mp4) for last do :; done; cat > "$last"; exit 0 ;;
    *h264_nvenc*) cat >/dev/null; exit 1 ;;
    *) exec ffmpeg "$@" ;;
esac
)sh");
        shim.close();
        QVERIFY(shim.setPermissions(QFile::ReadOwner | QFile::ExeOwner));
        int count = 0;
        auto r = encodeMp4(shim.fileName(), dir.filePath("final.mp4"), { 128, 96 }, 24, 3,
            { "h264", true }, [&](int i) {
                ++count;
                return frame(i);
            });
        QVERIFY2(r.ok, qPrintable(r.error));
        QCOMPARE(r.encoder, QString("libx264"));
        QCOMPARE(r.rejected, QStringList { "h264_nvenc" });
        QCOMPARE(count, 6);
    }
#endif
    void integration()
    {
        const auto exe = findFfmpeg();
        if (exe.isEmpty() || QStandardPaths::findExecutable("ffprobe").isEmpty())
            QSKIP("FFmpeg and ffprobe required");
        const bool all = qEnvironmentVariableIsSet("WP_TEST_CODECS");
        if (all)
            qInfo().noquote() << encoderDiagnostics(exe);
        QTemporaryDir dir;
        const QString out = dir.filePath(QString::fromUtf8("水.mp4"));
        for (const auto *codec : { "h264", "hevc", "av1" }) {
            const QString key(codec);
            if (key != "h264" && !all)
                continue;
            auto r = encodeMp4(
                exe, out, { 128, 96 }, 30, 5, { key, true }, [&](int i) { return frame(i); });
            QVERIFY2(r.ok, qPrintable(r.error));
            qInfo() << r.encoder << r.rejected;
            QProcess p;
            p.start("ffprobe",
                { "-v", "error", "-count_frames", "-select_streams", "v:0", "-show_entries",
                    "stream=codec_name,nb_read_frames,r_frame_rate", "-of",
                    "default=noprint_wrappers=1", out });
            QVERIFY(p.waitForFinished(30000));
            QCOMPARE(p.exitCode(), 0);
            const auto stream = p.readAllStandardOutput();
            QVERIFY(stream.contains("nb_read_frames=5"));
            QVERIFY(stream.contains("r_frame_rate=30/1"));
            QVERIFY(stream.contains("codec_name=" + key.toLatin1()));
        }
    }
};
QTEST_MAIN(TestEncoding)
#include "tst_gpu_encoding.moc"
