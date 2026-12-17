#include "app/CommandRegistry.h"
#include "core/Document.h"
#include "io/oca/OcaImport.h"
#include "render/Renderer.h"

#include <QAbstractButton>
#include <QApplication>
#include <QCheckBox>
#include <QFile>
#include <QFileDialog>
#include <QLineEdit>
#include <QMessageBox>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
using namespace wp;
namespace {
const QByteArray manifest = R"({
"width":100,"height":60,"frameRate":23.976,"startTime":10,"endTime":15,
"backgroundColor":[1,0,0,0.25],"layers":[
{"name":"Group","type":"grouplayer","position":[54,30],"childLayers":[
{"name":"Copy","type":"clonelayer","source":{"id":"x","timeOffset":1},"visible":false},
{"name":"Ink","id":"x","position":[58,30],"width":20,"height":20,"opacity":0.5,"frames":[
{"name":"a","fileName":"ink.png","position":[12,10],"frameNumber":9,"duration":3,"opacity":0.5},
{"name":"_blank","fileName":"","frameNumber":12,"duration":1},
{"name":"a","fileName":"ink.png","position":[12,10],"frameNumber":13,"duration":2,"opacity":0.5}]}]},
{"type":"vectorlayer","name":"unsupported"},
{"name":"Hidden","blendingMode":"multiply","visible":false,"frames":[{"frameNumber":10,"fileName":"ink.png"}]}]})";
bool writeFile(QString path, QByteArray bytes)
{
    QFile f(path);
    return f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size();
}
bool asset(QString path)
{
    QImage img(6, 6, QImage::Format_RGB32);
    img.fill(Qt::red);
    return img.save(path);
}
}
class TestOcaImport : public QObject {
    Q_OBJECT
private slots:
    void layersAndUndo()
    {
        QTemporaryDir tmp;
        auto path = tmp.filePath("ink.oca");
        QVERIFY(writeFile(path, manifest));
        QVERIFY(asset(tmp.filePath("ink.png")));
        io::OcaImport data;
        auto error = io::readOca(path, data);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(data.duration, 5);
        QCOMPARE(data.warnings.size(), 1);
        Document doc;
        auto width = doc.scene().width;
        auto frames = doc.scene().frameCount;
        QVERIFY(io::applyOca(doc, std::move(data), false));
        QCOMPARE(doc.undoStack()->count(), 1);
        auto &s = doc.scene();
        QCOMPARE(s.frameCount, 5);
        QCOMPARE(s.fps, 23.976);
        QCOMPARE(s.width, 100);
        QCOMPARE(s.backgroundColor.alpha(), 64);
        auto &top = s.root->children.front();
        QCOMPARE(top->name, "Hidden");
        QVERIFY(!top->visible);
        QCOMPARE(top->blend, BlendMode::Multiply);
        auto &group = s.root->children.at(1);
        QCOMPARE(group->children.size(), 2u);
        auto &ink = group->children.front();
        QCOMPARE(ink->name, "Ink");
        QCOMPARE(ink->drawings.size(), 1u);
        QCOMPARE(ink->exposure, QStringList({ "a", "a", "", "a", "a" }));
        auto &copy = group->children.back();
        QVERIFY(!copy->visible);
        QCOMPARE(copy->exposure, QStringList({ "a", "a", "a", "", "a" }));
        auto img = Renderer::renderFrame(s, 0, 1, true);
        QVERIFY(qAbs(img.pixelColor(64, 30).alpha() - 64) <= 1);
        QCOMPARE(img.pixelColor(60, 30).alpha(), 0);
        doc.undoStack()->undo();
        QCOMPARE(s.width, width);
        QCOMPARE(s.frameCount, frames);
        QCOMPARE(s.root->children.size(), 1u);
        doc.undoStack()->redo();
        QCOMPARE(s.root->children.size(), 3u);
    }
    void invalidAndCancelled()
    {
        QTemporaryDir tmp;
        QVERIFY(QDir(tmp.path()).mkdir("bundle"));
        auto path = tmp.filePath("bundle/scene.oca");
        QVERIFY(asset(tmp.filePath("outside.png")));
        io::OcaImport data;
        for (auto bytes : { QByteArray("{"), manifest,
                 QByteArray(manifest).replace("ink.png", "../outside.png") }) {
            QVERIFY(writeFile(path, bytes));
            QVERIFY(!io::readOca(path, data).isEmpty());
            QVERIFY(data.layers.empty());
        }
        QVERIFY(asset(tmp.filePath("bundle/ink.png")));
        for (auto bytes : { QByteArray(manifest).replace("13,", "12,"),
                 QByteArray(manifest).replace("23.976", "0"),
                 QByteArray(manifest).replace("15,", "9999999,"),
                 QByteArray(manifest).replace("10,", "10.5,") }) {
            QVERIFY(writeFile(path, bytes));
            QVERIFY(!io::readOca(path, data).isEmpty());
            QVERIFY(data.layers.empty());
        }
        QVERIFY(writeFile(path, manifest));
        std::atomic_bool cancel { true };
        QVERIFY(!io::readOca(path, data, &cancel).isEmpty());
        QVERIFY(data.layers.empty());
        Document doc;
        auto frames = doc.scene().frameCount;
        QVERIFY(io::readOca(path, data).isEmpty());
        QVERIFY(io::applyOca(doc, std::move(data)));
        QCOMPARE(doc.scene().frameCount, frames);
        QVERIFY(!io::applyOca(doc, std::move(data)));
    }
    void importCommand()
    {
        QStandardPaths::setTestModeEnabled(true);
        QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
        QTemporaryDir tmp;
        auto path = tmp.filePath("ink.oca");
        QVERIFY(writeFile(path, manifest));
        QVERIFY(asset(tmp.filePath("ink.png")));
        Document doc;
        for (const auto &cmd : CommandRegistry::commands()) {
            if (cmd.id != "file.importOca")
                continue;
            QCOMPARE(cmd.menu, "File/Import");
            for (bool accept : { false, true }) {
                bool sawWarning = false;
                int attempts = 0;
                QTimer driver;
                connect(&driver, &QTimer::timeout, &driver, [&] {
                    auto *modal = QApplication::activeModalWidget();
                    if (++attempts > 100) {
                        if (auto *dialog = qobject_cast<QDialog *>(modal))
                            dialog->reject();
                        return;
                    }
                    if (auto *picker = qobject_cast<QFileDialog *>(modal)) {
                        if (auto *edit = picker->findChild<QLineEdit *>("fileNameEdit"))
                            edit->setText(path);
                        else
                            picker->selectFile(path);
                        static_cast<QDialog *>(picker)->accept();
                    } else if (auto *box = qobject_cast<QMessageBox *>(modal)) {
                        sawWarning = box->detailedText().contains("unsupported") && box->checkBox()
                            && !box->checkBox()->isChecked();
                        if (!sawWarning) {
                            box->reject();
                            return;
                        }
                        box->checkBox()->setChecked(true);
                        box->button(accept ? QMessageBox::Ok : QMessageBox::Cancel)->click();
                    }
                });
                driver.start(30);
                cmd.run(AppContext { &doc });
                QVERIFY(sawWarning);
                QCOMPARE(doc.undoStack()->count(), accept ? 1 : 0);
            }
            QCOMPARE(doc.scene().frameCount, 5);
            return;
        }
        QFAIL("OCA import command not registered");
    }
    // Optional external interoperability fixtures from RxLaboratory/OCA examples.
    void referencePackages_data()
    {
        QTest::addColumn<QString>("path");
        QTest::addColumn<bool>("cropped");
        const auto root = qEnvironmentVariable("WP_OCA_EXAMPLES");
        if (root.isEmpty())
            QSKIP("Set WP_OCA_EXAMPLES to RxLaboratory/OCA/examples");
        QTest::newRow("1.2 cropped")
            << root + "/1.2.0/OCA_Example_Bird_cropped_layers.oca/OCA_Example_Bird.oca" << true;
        QTest::newRow("1.3 full") << root
                + "/1.3.0/OCA_Example_Bird_doc_size.oca/OCA_Example_Bird.oca"
                                  << false;
    }
    void referencePackages()
    {
        QFETCH(QString, path);
        QFETCH(bool, cropped);
        io::OcaImport data;
        auto error = io::readOca(path, data);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(data.duration, 33);
        QCOMPARE(data.size, QSize(1280, 720));
        QCOMPARE(data.fps, 12.);
        QCOMPARE(data.layers.size(), 5u);
        QCOMPARE(data.layers.at(1)->children.size(), 3u);
        QCOMPARE(data.layers.at(2)->name, "Bird Flying");
        // The 1.2 file has an explicit blank. The 1.3 file supplies
        // a partially opaque image held through the first eight frames.
        const auto *initial = data.layers.at(3)->drawingAt(0);
        QCOMPARE(initial == nullptr, cropped);
        QCOMPARE(data.layers.at(3)->drawingAt(7), initial);
        QVERIFY(data.layers.at(3)->drawingAt(8) != initial);
        QVERIFY(data.layers.at(3)->drawingAt(8));
        auto *first = data.layers.at(2)->drawingAt(0);
        QVERIFY(first);
        auto &b = first->layer(ArtLayer::Colour).bitmap;
        if (cropped) {
            QCOMPARE(b.origin, QPointF(-615, 119));
            QVERIFY(data.warnings.empty());
        } else {
            QCOMPARE(b.origin, QPointF(-640, -360));
            QVERIFY(data.warnings.join(" ").contains("Mountains"));
        }
    }
};
QTEST_MAIN(TestOcaImport)
#include "tst_oca_import.moc"
