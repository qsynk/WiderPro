// Dropping and pasting pictures, brushes and projects.

#include "app/DropTarget.h"
#include "canvas/CanvasView.h"
#include "core/Document.h"
#include "core/Pages.h"
#include "io/import/ImageImport.h"
#include "render/Renderer.h"
#include "tools/ToolManager.h"

#include <QClipboard>
#include <QDropEvent>
#include <QGuiApplication>
#include <QMainWindow>
#include <QMimeData>
#include <QTemporaryDir>
#include <QTest>
#include <QUndoStack>

using namespace wp;

namespace {

struct Window {
    Document doc;
    QMainWindow window;
    CanvasView *canvas = new CanvasView(&doc);
    ToolManager *tools = new ToolManager(&doc, canvas, &window);
    QStringList opened;
    DropTarget *target = nullptr;

    explicit Window(ProjectKind kind = ProjectKind::Illustration)
    {
        auto scene = Scene::createDefault();
        scene->kind = kind;
        scene->width = 400;
        scene->height = 300;
        doc.resetScene(std::move(scene));
        canvas->setToolManager(tools);
        window.setCentralWidget(canvas);
        window.resize(800, 600);
        window.show();
        canvas->resetView();
        target = new DropTarget(context(), [this](const QString &path) { opened << path; });
    }
    AppContext context() { return { &doc, tools, canvas, nullptr, &window }; }
    bool drop(const QMimeData &mime, const QPointF &stage)
    {
        const QPoint at = canvas->mapToView(stage).toPoint();
        QDragEnterEvent enter(at, Qt::CopyAction | Qt::MoveAction, &mime, Qt::LeftButton, {});
        QCoreApplication::sendEvent(canvas, &enter);
        QDropEvent drop(at, Qt::CopyAction | Qt::MoveAction, &mime, Qt::LeftButton, {});
        QCoreApplication::sendEvent(canvas, &drop);
        QCoreApplication::processEvents();
        return enter.isAccepted() && drop.isAccepted() && drop.dropAction() == Qt::CopyAction;
    }
};

} // namespace

class TestDrop : public QObject {
    Q_OBJECT

    QTemporaryDir m_dir;
    QString picture(const QString &name, int w, int h, const QColor &c)
    {
        QImage img(w, h, QImage::Format_RGB32);
        img.fill(c);
        const QString path = m_dir.filePath(name);
        img.save(path);
        return path;
    }

private slots:
    void landsWhereItIsDropped()
    {
        Window w;
        const int layers = int(w.doc.scene().layersInOrder().size());
        QMimeData mime;
        mime.setUrls({ QUrl::fromLocalFile(picture("red.png", 40, 20, Qt::red)) });
        QVERIFY(w.drop(mime, { 100, -50 }));
        QCOMPARE(w.doc.scene().layersInOrder().size(), layers + 1);
        QCOMPARE(w.doc.currentLayer()->name, QString("red"));
        const QImage img = Renderer::renderFrame(w.doc.scene(), 0);
        QVERIFY(img.pixelColor(300, 100).red() > 250 && img.pixelColor(300, 100).green() < 5);
        QVERIFY(img.pixelColor(283, 93).green() < 20); // In its own size of 40 x 20
        QVERIFY(img.pixelColor(275, 100).green() > 250);
        QCOMPARE(w.tools->currentTool()->id(), QString("transform"));
        QCOMPARE(w.doc.undoStack()->count(), 1);
        w.doc.undoStack()->undo();
        QCOMPARE(w.doc.scene().layersInOrder().size(), layers);
    }

    void largeOnesFitThePage()
    {
        Window w;
        QMimeData mime; // As from a browser: the picture itself
        QImage big(4000, 3000, QImage::Format_RGB32);
        big.fill(Qt::blue);
        mime.setImageData(big);
        QVERIFY(w.drop(mime, { 0, 0 }));
        const QImage img = Renderer::renderFrame(w.doc.scene(), 0);
        QVERIFY(img.pixelColor(5, 5).blue() > 250 && img.pixelColor(5, 5).red() < 5);
        QVERIFY(img.pixelColor(394, 294).red() < 5);
    }

    void projectsOpenAndOthersAreRefused()
    {
        Window w;
        QMimeData project;
        project.setUrls({ QUrl::fromLocalFile("/some/where/a.wpro") });
        QVERIFY(w.drop(project, {}));
        QCOMPARE(w.opened, QStringList { "/some/where/a.wpro" });
        QMimeData text;
        text.setText("hello");
        QVERIFY(!DropTarget::takes(&text));
        QMimeData other;
        other.setUrls({ QUrl::fromLocalFile("/some/where/a.exe") });
        QVERIFY(!DropTarget::takes(&other));
    }

    void stripOfPartsFromPictures()
    {
        Window w(ProjectKind::Webtoon);
        const QStringList files { picture("s10.png", 200, 300, Qt::blue), picture("s2.png", 800, 400, Qt::red),
            picture("s1.png", 400, 500, Qt::green) };
        QString error;
        QCOMPARE(DropTarget::placeFiles(w.context(), files, DropTarget::Several::Pages, nullptr, &error), 3);
        QVERIFY(error.isEmpty());
        QCOMPARE(w.doc.pages().size(), 3); // The empty first part is used
        const int heights[] = { 500, 200, 600 }; // s1, s2, s10, each as wide as the strip
        const QColor colours[] = { Qt::green, Qt::red, Qt::blue };
        for (int i = 0; i < 3; ++i) {
            w.doc.goToPage(i);
            const QImage img = Renderer::renderFrame(w.doc.scene(), 0);
            QCOMPARE(img.size(), QSize(400, heights[i]));
            for (const QPoint p : { QPoint(3, 3), QPoint(396, heights[i] - 4) })
                QVERIFY2(std::abs(img.pixelColor(p).red() - colours[i].red()) < 5
                        && std::abs(img.pixelColor(p).blue() - colours[i].blue()) < 5,
                    qPrintable(QString::number(i)));
        }
        while (w.doc.undoStack()->canUndo())
            w.doc.undoStack()->undo();
        QCOMPARE(w.doc.pages().size(), 1);
    }

    void namesWhatCannotBeRead()
    {
        Window w;
        QFile broken(m_dir.filePath("broken.png"));
        QVERIFY(broken.open(QIODevice::WriteOnly));
        broken.write("no picture");
        broken.close();
        QString error;
        QCOMPARE(DropTarget::placeFiles(w.context(), { broken.fileName(), picture("ok.png", 10, 10, Qt::red) },
                     DropTarget::Several::Layers, nullptr, &error), 1);
        QVERIFY(error.contains("broken.png"));
    }

    void pasteOntoALineLayer()
    {
        Window w;
        w.doc.modifyLayer(w.doc.currentLayerUid(), "lines", [](Layer &l) { l.artMode.fill(ArtMode::Vector); });
        QImage img(30, 30, QImage::Format_RGB32);
        img.fill(Qt::red);
        QGuiApplication::clipboard()->setImage(img);
        const auto layers = w.doc.scene().layersInOrder().size();
        QVERIFY(DropTarget::paste(w.context()));
        QCOMPARE(w.doc.scene().layersInOrder().size(), layers + 1);
        QVERIFY(Renderer::renderFrame(w.doc.scene(), 0).pixelColor(200, 150).green() < 5);
    }
};

QTEST_MAIN(TestDrop)
#include "tst_drop.moc"
