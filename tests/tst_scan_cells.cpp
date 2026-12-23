#include "app/CommandRegistry.h"
#include "core/Document.h"
#include "io/ProjectIO.h"
#include "io/scan/ScanCells.h"
#include "io/scan/ScanCommand.h"

#include <QApplication>
#include <QBuffer>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QMessageBox>
#include <QPushButton>
#include <QSpinBox>
#include <QTemporaryDir>
#include <QTest>
#include <QThread>
#include <QTimer>
#include <QtEndian>

using namespace wp;
using namespace wp::scan;
namespace {
QByteArray page(QColor ink, QSize size = { 13, 9 })
{
    QImage img(size, QImage::Format_RGB32);
    img.fill(Qt::white);
    img.setPixelColor(3, 2, ink);
    QBuffer bmp;
    bmp.open(QIODevice::WriteOnly);
    img.save(&bmp, "BMP");
    return bmp.data().mid(14);
}
class Fake final : public Scanner {
public:
    QVector<QByteArray> pages;
    Result finish;
    int calls = 0, maximum = 0;
    bool feeder = false;
    bool waitAfterPages = false;
    std::atomic_bool waiting { false };
    std::string selected;
    Result devices(std::vector<Device> &out, const std::atomic_bool &) override
    {
        out = { { "bed", "Flatbed" }, { "adf", "Feeder" } };
        return { };
    }
    Result scan(const std::string &id, bool feed, int limit, const Receive &receive,
        const std::atomic_bool &cancel) override
    {
        selected = id;
        feeder = feed;
        maximum = limit;
        ++calls;
        for (const auto &bytes : pages) {
            if (cancel.load())
                return { Status::Cancelled };
            if (!receive(reinterpret_cast<const unsigned char *>(bytes.constData()), bytes.size()))
                return { Status::Rejected };
        }
        if (waitAfterPages) {
            waiting = true;
            for (int i = 0; i < 500 && !cancel.load(); ++i)
                QThread::msleep(5);
            if (cancel.load())
                return { Status::Cancelled };
        }
        return finish;
    }
};
void setup(Document &doc)
{
    doc.setSceneSettings(120, 90, 24, 12, Qt::white);
    doc.undoStack()->clear();
}
}
class TestScanCells : public QObject {
    Q_OBJECT
private slots:
    void shortFeederAndUndo()
    {
        Document doc;
        setup(doc);
        auto *layer = doc.currentLayer();
        const auto old = doc.createDrawing(layer->uid, 0);
        doc.exposeDrawing(layer->uid, 0, 1, old);
        const auto other = doc.createDrawing(layer->uid, 11);
        const auto before = layer->exposure;
        const auto count = layer->drawings.size();
        doc.setCellSelection({ { layer->uid }, 2, 9 });
        doc.undoStack()->clear();
        auto plan = target(doc);
        QCOMPARE(plan.start, 2);
        plan.feeder = true;
        plan.limit = 4;
        plan.hold = 2;
        QVERIFY(validate(doc, plan).isEmpty());
        Fake scanner;
        scanner.pages = { page(Qt::red), page(Qt::white), page(Qt::blue) };
        std::atomic_bool cancel { false };
        int progress = 0;
        auto raw = acquire(scanner, "adf", plan, cancel, [&](int n) { progress = n; });
        QVERIFY2(raw.ready(), qPrintable(raw.error));
        QCOMPARE(progress, 3);
        QCOMPARE(raw.received, 3);
        QVERIFY(scanner.feeder && scanner.maximum == 4 && scanner.selected == "adf");
        auto cropped = prepare(raw, { 2, 1, 8, 6 }, true, cancel);
        QCOMPARE(cropped.pages.size(), 2);
        QCOMPARE(cropped.pages[0].pixelColor(1, 1), QColor(Qt::red));
        QCOMPARE(cropped.pages[1].pixelColor(1, 1), QColor(Qt::blue));
        QCOMPARE(layer->exposure, before);
        QCOMPARE(doc.undoStack()->count(), 0);
        QVERIFY(commit(doc, plan, cropped).isEmpty());
        QCOMPARE(doc.undoStack()->count(), 1);
        QCOMPARE(layer->drawings.size(), count + 2);
        QCOMPARE(layer->exposure[0], old);
        QCOMPARE(layer->exposure[11], other);
        QCOMPARE(layer->exposure[2], layer->exposure[3]);
        QCOMPARE(layer->exposure[4], layer->exposure[5]);
        QVERIFY(layer->exposure[3] != layer->exposure[4]);
        QVERIFY(!layer->drawingAt(6));
        const auto &b = layer->drawingAt(2)->layer(ArtLayer::Line).bitmap;
        QCOMPARE(b.bounds(), QRectF(-60, -45, 120, 90));
        QCOMPARE(b.scale, 15.);
        const auto after = layer->exposure;
        doc.undoStack()->undo();
        QCOMPARE(layer->drawings.size(), count);
        QCOMPARE(layer->exposure, before);
        doc.undoStack()->redo();
        QCOMPARE(layer->exposure, after);
        QTemporaryDir dir;
        auto path = dir.filePath("scans.wpro");
        QString error;
        QVERIFY2(io::saveScene(doc.scene(), path, &error), qPrintable(error));
        auto copy = io::loadScene(path, &error);
        QVERIFY2(copy, qPrintable(error));
        auto *saved = copy->findLayer(layer->uid);
        QVERIFY(saved && saved->drawingAt(5));
        QCOMPARE(saved->exposure, after);
        QCOMPARE(saved->drawingAt(5)->layer(ArtLayer::Line).bitmap.image.pixelColor(1, 1),
            QColor(Qt::blue));
    }
    void protectedTargets()
    {
        Document doc;
        setup(doc);
        auto *layer = doc.currentLayer();
        auto name = doc.createDrawing(layer->uid, 4);
        doc.exposeDrawing(layer->uid, 4, 6, name);
        auto exposure = layer->exposure;
        doc.undoStack()->clear();
        auto plan = target(doc);
        plan.start = 3;
        plan.hold = 2;
        QVERIFY(!validate(doc, plan).isEmpty());
        plan.start = 5;
        plan.hold = 1;
        QVERIFY(!validate(doc, plan).isEmpty());
        plan.start = 11;
        plan.hold = 2;
        QVERIFY(!validate(doc, plan).isEmpty());
        plan.start = 0;
        QVERIFY(validate(doc, plan).isEmpty());
        Fake scanner;
        scanner.pages = { page(Qt::black) };
        std::atomic_bool cancel { false };
        auto batch = acquire(scanner, "bed", plan, cancel);
        QVERIFY(batch.ready());
        layer->locked = true;
        QVERIFY(!commit(doc, plan, batch).isEmpty());
        layer->locked = false;
        layer->parent->locked = true;
        QVERIFY(!commit(doc, plan, batch).isEmpty());
        layer->parent->locked = false;
        layer->lockAlpha = true;
        QVERIFY(!commit(doc, plan, batch).isEmpty());
        layer->lockAlpha = false;
        layer->fileSource = "link";
        QVERIFY(!commit(doc, plan, batch).isEmpty());
        layer->fileSource.clear();
        layer->exposure[1] = name;
        QVERIFY(!commit(doc, plan, batch).isEmpty());
        layer->exposure = exposure;
        doc.notifyLayerChanged(layer->uid);
        QVERIFY(!commit(doc, plan, batch).isEmpty());
        QCOMPARE(layer->exposure, exposure);
        QCOMPARE(doc.undoStack()->count(), 0);
        QCOMPARE(layer->drawings.size(), 1u);
    }
    void blankAndBounds()
    {
        Plan plan;
        plan.feeder = true;
        plan.limit = 2;
        Fake scanner;
        scanner.pages = { page(Qt::white), page(Qt::red, { 7, 6 }) };
        std::atomic_bool cancel { false };
        auto batch = acquire(scanner, "adf", plan, cancel);
        QVERIFY(batch.ready());
        QCOMPARE(prepare(batch, { }, false, cancel).pages.size(), 2);
        QCOMPARE(prepare(batch, { }, true, cancel).pages.size(), 1);
        QVERIFY(!prepare(batch, { 0, 0, 3, 2 }, true, cancel).ready());
        for (auto rect :
            { QRect(-1, 0, 3, 2), QRect(2, 2, 0, 3), QRect(0, 0, 8, 5), QRect(0, 0, 2, 7) })
            QVERIFY(!prepare(batch, rect, false, cancel).ready());
        QCOMPARE(prepare(batch, { 0, 0, 7, 6 }, false, cancel).pages.last().size(), QSize(7, 6));
        cancel = true;
        QVERIFY(prepare(batch, { }, true, cancel).cancelled);
    }
    void failuresAndCancellation()
    {
        Document doc;
        setup(doc);
        auto plan = target(doc);
        plan.feeder = true;
        plan.limit = 3;
        Fake scanner;
        std::atomic_bool cancel { false };
        QVERIFY(!acquire(scanner, "adf", plan, cancel).ready());
        scanner.pages = { page(Qt::red) };
        scanner.finish = { Status::Transfer, 20 };
        // A jam keeps the pages already received and says what happened.
        auto jammed = acquire(scanner, "adf", plan, cancel);
        QVERIFY(jammed.ready() && !jammed.warning.isEmpty());
        QCOMPARE(jammed.pages.size(), 1);
        scanner.pages.clear();
        auto failed = acquire(scanner, "adf", plan, cancel);
        QVERIFY(!failed.error.isEmpty() && failed.pages.isEmpty());
        QVERIFY(!commit(doc, plan, failed).isEmpty());
        scanner.pages = { page(Qt::red) };
        scanner.finish = { Status::Cancelled };
        QVERIFY(acquire(scanner, "adf", plan, cancel).cancelled);
        scanner.finish = { };
        scanner.pages.append(page(Qt::blue));
        auto stopped = acquire(scanner, "adf", plan, cancel, [&](int) { cancel = true; });
        QVERIFY(stopped.cancelled && stopped.pages.isEmpty());
        QVERIFY(!commit(doc, plan, stopped).isEmpty());
        int calls = scanner.calls;
        QVERIFY(acquire(scanner, "adf", plan, cancel).cancelled);
        QCOMPARE(scanner.calls, calls);
        cancel = false;
        plan.limit = 1;
        QVERIFY(!acquire(scanner, "adf", plan, cancel).ready());
        QCOMPARE(doc.undoStack()->count(), 0);
        QVERIFY(doc.currentLayer()->drawings.empty());
    }
    void pagesBeyondTheBudget()
    {
        Plan plan;
        plan.feeder = true;
        plan.limit = 4;
        Fake scanner;
        // Each page is 25 megapixels: two fit in the 64 megapixel batch.
        const auto large = page(Qt::red, { 5000, 5000 });
        scanner.pages = { large, large, large, page(Qt::blue) };
        std::atomic_bool cancel { false };
        int progress = 0;
        const auto batch = acquire(scanner, "adf", plan, cancel, [&](int n) { progress = n; });
        QVERIFY2(batch.ready(), qPrintable(batch.error));
        QCOMPARE(batch.pages.size(), 2);
        QCOMPARE(batch.received, 2);
        QCOMPARE(progress, 4);
        QVERIFY(batch.warning.contains("2 page"));
    }
    void dib()
    {
        Fake scanner;
        std::atomic_bool cancel { false };
        QByteArray mono(52, 0);
        auto *p = reinterpret_cast<uchar *>(mono.data());
        qToLittleEndian<quint32>(40, p);
        qToLittleEndian<quint32>(2, p + 4);
        qToLittleEndian<qint32>(-1, p + 8);
        qToLittleEndian<quint16>(1, p + 12);
        qToLittleEndian<quint16>(1, p + 14);
        mono[44] = mono[45] = mono[46] = char(255);
        mono[48] = char(0x80);
        scanner.pages = { mono };
        auto batch = acquire(scanner, "bed", { }, cancel);
        QVERIFY(batch.ready());
        QCOMPARE(batch.pages.first().pixelColor(0, 0), QColor(Qt::white));
        QCOMPARE(batch.pages.first().pixelColor(1, 0), QColor(Qt::black));
        auto huge = mono;
        qToLittleEndian<quint32>(16384, huge.data() + 4);
        qToLittleEndian<quint32>(16384, huge.data() + 8);
        auto compressed = mono;
        compressed[16] = 1;
        for (const auto &bad : { huge, compressed, mono.chopped(1), QByteArray() }) {
            scanner.pages = { bad };
            QVERIFY(!acquire(scanner, "bed", { }, cancel).ready());
        }
    }
    void dialog()
    {
        Document doc;
        setup(doc);
        Fake scanner;
        scanner.pages = { page(Qt::red), page(Qt::white) };
        QTimer drive;
        bool options = false, review = false, warning = false, dragged = false;
        connect(&drive, &QTimer::timeout, this, [&] {
            auto *d = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            if (!d)
                return;
            if (auto *box = qobject_cast<QMessageBox *>(d)) {
                warning = true;
                box->reject();
            } else if (d->objectName() == "scanOptions") {
                options = true;
                d->findChild<QComboBox *>("scanner")->setCurrentIndex(1);
                d->findChild<QCheckBox *>("feeder")->click();
                d->findChild<QSpinBox *>("pageLimit")->setValue(3);
                d->findChild<QSpinBox *>("firstFrame")->setValue(3);
                d->accept();
            } else if (d->objectName() == "scanReview") {
                review = true;
                auto *preview = d->findChild<QWidget *>("scanPreview");
                auto area
                    = QRectF(QPointF(), QSizeF(13, 9).scaled(preview->size(), Qt::KeepAspectRatio));
                area.moveCenter(QRectF(preview->rect()).center());
                auto point = [&](double x, double y) {
                    return (area.topLeft()
                        + QPointF((x + .5) * area.width() / 13, (y + .5) * area.height() / 9))
                        .toPoint();
                };
                QTest::mousePress(preview, Qt::LeftButton, { }, point(9, 8));
                QTest::mouseRelease(preview, Qt::LeftButton, { }, point(1, 0));
                dragged = d->findChild<QSpinBox *>("cropWidth")->value() == 9
                    && d->findChild<QSpinBox *>("cropX")->value() == 1;
                d->findChild<QCheckBox *>("skipWhite")->click();
                d->findChild<QSpinBox *>("cropWidth")->setValue(9);
                d->findChild<QSpinBox *>("cropX")->setValue(1);
                d->findChild<QSpinBox *>("page")->setValue(2);
                d->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->click();
            }
        });
        drive.start(20);
        wp::scan::run({ &doc }, scanner);
        QVERIFY(options && review && !warning && dragged);
        QVERIFY(scanner.selected == "adf" && scanner.feeder && scanner.maximum == 3);
        auto *layer = doc.currentLayer();
        QCOMPARE(layer->drawings.size(), 1u);
        QVERIFY(layer->drawingAt(2));
        QCOMPARE(layer->drawingAt(2)->layer(ArtLayer::Line).bitmap.image.size(), QSize(9, 9));
        QCOMPARE(doc.undoStack()->count(), 1);
    }
    void cancelDialog_data()
    {
        QTest::addColumn<bool>("duringTransfer");
        QTest::newRow("during transfer") << true;
        QTest::newRow("review") << false;
    }
    void cancelDialog()
    {
        QFETCH(bool, duringTransfer);
        Document doc;
        setup(doc);
        Fake scanner;
        scanner.pages = { page(Qt::red) };
        scanner.waitAfterPages = duringTransfer;
        bool cancelled = false;
        QTimer drive;
        connect(&drive, &QTimer::timeout, this, [&] {
            auto *dlg = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            if (!dlg)
                return;
            if (dlg->objectName() == "scanOptions")
                dlg->accept();
            else if (dlg->objectName() == "scanProgress" && scanner.waiting.load()) {
                cancelled = true;
                dlg->reject();
            } else if (dlg->objectName() == "scanReview") {
                cancelled = !duringTransfer;
                dlg->reject();
            } else if (qobject_cast<QMessageBox *>(dlg))
                dlg->reject();
        });
        drive.start(15);
        wp::scan::run({ &doc }, scanner);
        QVERIFY(cancelled);
        QCOMPARE(doc.undoStack()->count(), 0);
        QVERIFY(doc.currentLayer()->drawings.empty());
    }
    void platform()
    {
#ifdef Q_OS_WIN
        bool registered = false;
        for (const auto &cmd : CommandRegistry::commands())
            if (cmd.id == "timesheet.scanCells")
                registered = true;
        QVERIFY(registered);
#else
        Twain device;
        std::vector<Device> sources;
        std::atomic_bool cancel { false };
        QCOMPARE(device.devices(sources, cancel).status, Status::Unavailable);
#endif
    }
};
QTEST_MAIN(TestScanCells)
#include "tst_scan_cells.moc"
