#include "app/CommandRegistry.h"
#include "core/Document.h"
#include "io/export/TimesheetCsv.h"

#include <QFile>
#include <QTemporaryDir>
#include <QTest>

using namespace wp;
using io::TimesheetCsv;

class TimesheetCsvTest : public QObject {
    Q_OBJECT
private slots:
    void unicodeAndTiming()
    {
        Document doc;
        auto &scene = doc.scene();
        scene.frameCount = 5;
        scene.fps = 23.976;
        auto *l = doc.currentLayer();
        l->name = QStringLiteral("線,\"あ\"");
        const auto cel = QStringLiteral("A,\"01\"");
        l->exposure = { cel, cel, "", cel };
        auto &drawing = l->drawings[cel];
        drawing.mark = DrawingMark::Key;
        drawing.retake = true;
        drawing.retakeRound = 2;
        l->cellNotes[1] = QStringLiteral("口,開");
        scene.timesheet.dialogue.append(
            { newUid(), 0, 1, QStringLiteral("Ren,蓮"), QStringLiteral("「Hi, \"A\"」\n次") });
        scene.timesheet.cameraNotes[2] = QStringLiteral("PAN →");
        scene.timesheet.memos[2] = QStringLiteral("a\r\nb");
        TimesheetCsv sheet(scene);
        // Later edits must not leak into an export in progress.
        l->exposure.clear();
        scene.timesheet.memos.clear();
        QTemporaryDir dir;
        const auto path = dir.filePath(QStringLiteral("原画.csv"));
        QString error;
        int seen = 0;
        QVERIFY2(
            sheet.write(path, &error, [&](int n, int total) { return ++seen == n && total == 5; }),
            qPrintable(error));
        QCOMPARE(seen, 5);
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        const auto data = file.readAll();
        QVERIFY(data.contains(QByteArray(R"("1 線,""あ"" / Cel")")));
        QVERIFY(data.contains(QByteArray("\"Ren,蓮\",\"「Hi, \"\"A\"\"」\n次\"")));
        QVERIFY(data.contains(QByteArray("\"A,\"\"01\"\"\",\"hold\",\"K\",\"2\",\"口,開\"")));
        QVERIFY(data.contains(QByteArray("\"PAN →\",\"a\r\nb\"\r\n")));
        QCOMPARE(data.count("\"blank\""), 2);
        QCOMPARE(data.count("\"start\""), 2);
        QCOMPARE(data.count("\"hold\""), 1);
        QCOMPARE(data.count("\"23.976\""), 5);
        QVERIFY(data.endsWith("\r\n"));
        file.close();
        if (qEnvironmentVariableIsSet("WP_CSV_SAMPLE"))
            QVERIFY(file.copy(qEnvironmentVariable("WP_CSV_SAMPLE")));
    }
    void sheetOrder()
    {
        Document doc;
        doc.addLayer(LayerType::Drawing, "second");
        const auto columns = doc.scene().outputDrawingLayers();
        QCOMPARE(columns.size(), 2);
        columns[0]->name = columns[1]->name = "A";
        columns[0]->visible = false;
        columns[0]->exposure = { "first" };
        columns[1]->exposure = { "second" };
        auto *saved = doc.addLayer(LayerType::Drawing, "saved selection");
        saved->selectionStore = true;
        QTemporaryDir dir;
        QFile file(dir.filePath("layers.csv"));
        QString error;
        QVERIFY(TimesheetCsv(doc.scene()).write(file.fileName(), &error));
        QVERIFY(file.open(QIODevice::ReadOnly));
        const auto header = file.readLine(), row = file.readLine();
        QVERIFY(!header.contains("saved selection"));
        QVERIFY(header.contains("1 A / Cel"));
        QVERIFY(header.indexOf("1 A / Cel") < header.indexOf("2 A / Cel"));
        QVERIFY(row.contains("first"));
        QVERIFY(row.indexOf("first") < row.indexOf("second"));
    }
    void cancellationAndFailure()
    {
        Scene scene;
        scene.frameCount = 3;
        QTemporaryDir dir;
        QFile file(dir.filePath("keep.csv"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("keep");
        file.close();
        QString error;
        QVERIFY(
            !TimesheetCsv(scene).write(file.fileName(), &error, [](int i, int) { return i < 2; }));
        QVERIFY(error.isEmpty());
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), QByteArray("keep"));
        file.close();
        QVERIFY(!TimesheetCsv(scene).write(dir.path(), &error));
        QVERIFY(!error.isEmpty());
        scene.fps = 0;
        QVERIFY(!TimesheetCsv(scene).write(file.fileName(), &error));
        QVERIFY(!error.isEmpty());
        bool registered = false;
        for (const auto &cmd : CommandRegistry::commands())
            if (cmd.id == "timesheet.exportCsv" && cmd.menu == "Timeline" && cmd.run)
                registered = true;
        QVERIFY(registered);
    }
};
QTEST_MAIN(TimesheetCsvTest)
#include "tst_timesheet_csv.moc"
