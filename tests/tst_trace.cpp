#include "app/CommandRegistry.h"
#include "app/trace/TraceOps.h"
#include "canvas/CanvasView.h"
#include "core/Document.h"
#include "io/ProjectIO.h"

#include <QComboBox>
#include <QMainWindow>
#include <QPainter>
#include <QPointer>
#include <QPushButton>
#include <QTemporaryDir>
#include <QTest>
#include <QUndoStack>

using namespace wp;

class TestTrace : public QObject {
    Q_OBJECT
    static void draw(Document &doc, int frame)
    {
        auto *l = doc.currentLayer();
        const QString name = doc.createDrawing(l->uid, frame);
        Drawing d = l->drawings.at(name);
        QImage image(80, 40, QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::transparent);
        QPainter p(&image);
        p.fillRect(5, 6, 70, 5, Qt::red);
        p.fillRect(5, 26, 70, 5, Qt::blue);
        p.end();
        d.layer(ArtLayer::Line).bitmap = { image, QPointF(-10, -10), 2 };
        doc.setDrawing(l->uid, d, "Paint");
        doc.exposeDrawing(l->uid, frame, frame + 2, name);
    }
    static CommandInfo command()
    {
        for (const auto &cmd : CommandRegistry::commands())
            if (cmd.id == "drawing.trace")
                return cmd;
        return { };
    }
private slots:
    void commandUndoAndFile()
    {
        Document doc;
        draw(doc, 0);
        draw(doc, 3);
        doc.setCurrentFrame(0);
        QMainWindow window;
        window.resize(900, 760);
        window.show();
        AppContext ctx;
        ctx.doc = &doc;
        ctx.window = &window;
        auto cmd = command();
        QVERIFY(cmd.run && cmd.enabled(ctx));
        Layer *source = doc.currentLayer();
        const int before = doc.undoStack()->index();
        cmd.run(ctx);
        auto *scope = window.findChild<QComboBox *>("traceScope");
        auto *convert = window.findChild<QPushButton *>("traceConvert");
        QVERIFY(scope && convert);
        scope->setCurrentIndex(2);
        convert->click();
        QTRY_COMPARE_WITH_TIMEOUT(doc.undoStack()->index(), before + 1, 15000);
        auto *l = doc.currentLayer();
        QVERIFY(l && l != source && !source->visible);
        QCOMPARE(l->indexInParent() + 1, source->indexInParent());
        QCOMPARE(l->drawings.size(), std::size_t(2));
        QCOMPARE(l->exposure, source->exposure);
        const auto &strokes = doc.currentDrawing()->layer(ArtLayer::Line).strokes;
        QCOMPARE(strokes.size(), 2);
        QCOMPARE(strokes.first().width, 10.f);
        QCOMPARE(strokes.first().points.first().pos.y(), 7.);
        QTemporaryDir dir;
        const auto path = dir.filePath("trace.wpro");
        QString error;
        QVERIFY2(io::saveScene(doc.scene(), path, &error), qPrintable(error));
        auto copy = io::loadScene(path, &error);
        QVERIFY2(copy, qPrintable(error));
        auto *loaded = copy->findLayer(l->uid);
        QVERIFY(loaded && loaded->drawingAt(3));
        QCOMPARE(loaded->drawingAt(3)->layer(ArtLayer::Line).strokes.size(), 2);
        const auto uid = l->uid;
        doc.undoStack()->undo();
        QVERIFY(source->visible && !doc.scene().findLayer(uid));
        QVERIFY(!source->drawingAt(0)->layer(ArtLayer::Line).bitmap.isNull());
        doc.undoStack()->redo();
        QVERIFY(!source->visible && doc.scene().findLayer(uid));
    }
    void previewAndCancel()
    {
        Document doc;
        draw(doc, 0);
        QMainWindow window;
        auto *canvas = new CanvasView(&doc);
        window.setCentralWidget(canvas);
        window.resize(900, 760);
        window.show();
        const auto previous = canvas->children();
        const int before = doc.undoStack()->index();
        AppContext ctx { &doc, nullptr, canvas, nullptr, &window };
        auto cmd = command();
        QVERIFY(cmd.run && cmd.enabled(ctx));
        cmd.run(ctx);
        QPointer<QWidget> overlay;
        for (auto *child : canvas->children())
            if (!previous.contains(child) && child->isWidgetType())
                overlay = qobject_cast<QWidget *>(child);
        QVERIFY(overlay);
        QTRY_VERIFY_WITH_TIMEOUT(overlay && overlay->isVisible(), 15000);
        QCOMPARE(overlay->size(), canvas->size());
        QCOMPARE(doc.undoStack()->index(), before);
        auto *convert = window.findChild<QPushButton *>("traceConvert");
        auto *cancel = window.findChild<QPushButton *>("traceCancel");
        QVERIFY(convert && cancel);
        convert->click();
        cancel->click();
        QTRY_VERIFY(overlay.isNull());
        QCOMPARE(doc.undoStack()->index(), before);
        QVERIFY(doc.currentLayer()->visible);
    }
    void cancelAndStaleResult()
    {
        Document doc;
        draw(doc, 0);
        auto job = trace::capture(doc, { });
        QVERIFY(job);
        const int before = doc.undoStack()->index();
        job->cancelled = true;
        QVERIFY(!job->run() && !job->apply(doc));
        QCOMPARE(doc.undoStack()->index(), before);
        job = trace::capture(doc, { });
        QVERIFY(job->run());
        doc.setCurrentFrame(1);
        QVERIFY(!job->apply(doc));
        QVERIFY(doc.currentLayer()->visible);
    }
    void selectionAndColours()
    {
        Document doc;
        draw(doc, 0);
        QPainterPath path;
        path.addRect(QRectF(0, 0, 160, 20));
        doc.setSelection(SelectionMask::fromPath(path), "Select");
        trace::Settings settings;
        settings.scope = trace::Scope::Selection;
        settings.colours = trace::Colours::Separate;
        settings.options.what = 3;
        auto job = trace::capture(doc, settings);
        QVERIFY(job && job->run());
        QCOMPARE(job->layers.size(), std::size_t(1));
        QVERIFY(job->layers.contains(0xffff0000u));
        settings.scope = trace::Scope::Current;
        job = trace::capture(doc, settings);
        QVERIFY(job && job->run());
        QCOMPARE(job->layers.size(), std::size_t(2));
        QVERIFY(job->apply(doc));
        const auto &result = doc.currentDrawing()->layer(ArtLayer::Line);
        QCOMPARE(result.strokes.size(), 1);
        QCOMPARE(result.fills.size(), 1);
        QCOMPARE(result.fills.first().path.boundingRect().width(), 140.);
    }
};
QTEST_MAIN(TestTrace)
#include "tst_trace.moc"
