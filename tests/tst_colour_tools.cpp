#include "PerfSupport.h"
#include "app/CommandRegistry.h"
#include "app/Preferences.h"
#include "app/Theme.h"
#include "canvas/CanvasView.h"
#include "core/Document.h"
#include "io/ProjectIO.h"
#include "panels/PanelRegistry.h"
#include "panels/colour/ColourSliders.h"
#include "panels/colour/PrintPreview.h"
#include "tools/inkpaint/DropperTool.h"
#include "tools/inkpaint/PaintTool.h"
#include "widerpro_rs.h"
#include "widgets/OptionsForm.h"
#include "widgets/kit/Kit.h"

#include <QApplication>
#include <QDir>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QLabel>
#include <QMainWindow>
#include <QMimeData>
#include <QPainter>
#include <QPixmap>
#include <QPushButton>
#include <QStackedWidget>
#include <QTemporaryDir>
#include <QTest>
#include <QUndoStack>
#include <QUrl>

#include <algorithm>
#include <cstdint>
#include <memory>
#include <vector>

using namespace wp;
namespace {
void draw(Document &doc)
{
    doc.setSceneSettings(320, 240, 24, 8, Qt::white);
    doc.setCurrentArtLayer(ArtLayer::Line);
    auto *l = doc.currentLayer();
    const auto name = doc.createDrawing(l->uid, 0);
    Drawing d = l->drawings.at(name);
    QImage img(320, 240, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::white);
    {
        QPainter p(&img);
        p.fillRect(80, 50, 150, 150, QColor(32, 150, 168));
        p.setBrush(QColor(245, 176, 56));
        p.setPen(QPen(Qt::black, 4));
        p.drawEllipse(130, 40, 130, 130);
        p.fillRect(91, 78, 48, 100, QColor(158, 48, 72));
    }
    d.layer(ArtLayer::Line).bitmap = { img, QPointF(-160, -120), 1. };
    doc.setDrawing(l->uid, d, "Picture");
    doc.undoStack()->clear();
}
CommandInfo command(const QString &id)
{
    for (const auto &cmd : CommandRegistry::commands())
        if (cmd.id == id)
            return cmd;
    return { };
}
void shot(QWidget &widget, const QString &name)
{
    const QString dir = qEnvironmentVariable("WP_COLOUR_SHOTS");
    if (dir.isEmpty())
        return;
    QDir().mkpath(dir);
    widget.show();
    QTest::qWait(250); // Let the selection mark reach its tab.
    QVERIFY(widget.grab().save(dir + "/" + name + ".png"));
}
}
class TestColourTools : public QObject {
    Q_OBJECT
private slots:
    void init()
    {
        Theme::apply("dark");
        PaintTool::settings() = { };
        DropperTool::settings() = { };
    }
    void fill()
    {
        Document doc;
        draw(doc);
        Drawing d = *doc.currentDrawing();
        auto &img = d.layer(ArtLayer::Line).bitmap.edit();
        img.fill(Qt::transparent);
        QPainter p(&img);
        p.setPen(Qt::black);
        p.drawRect(80, 60, 160, 120);
        p.end();
        img.setPixel(160, 60, 0);
        doc.setDrawing(doc.currentLayerUid(), d, "Gap");
        doc.setCurrentColor(freeColor(Qt::red));
        PaintTool tool(paintops::PaintMode::Paint);
        tool.setContext(&doc, nullptr, nullptr);
        PaintTool::settings().gapIndex = 1;
        const auto pixel = [&](int x, int y) {
            return doc.currentDrawing()->layer(ArtLayer::Line).bitmap.image().pixel(x, y);
        };
        const int index = doc.undoStack()->index();
        tool.hover({ });
        QTRY_VERIFY_WITH_TIMEOUT(!tool.preview().helpers().isEmpty(), 10000);
        if (qEnvironmentVariableIsSet("WP_COLOUR_SHOTS")) {
            CanvasView canvas(&doc);
            canvas.resize(640, 480);
            canvas.show();
            canvas.resetView();
            PaintTool::settings().drag = 3;
            ToolEvent drag;
            drag.viewPos = canvas.stageToView().map(drag.stagePos);
            tool.press(drag);
            drag.viewPos.rx() += 20;
            tool.move(drag);
            QTRY_VERIFY_WITH_TIMEOUT(!tool.preview().helpers().isEmpty(), 10000);
            auto pixmap = canvas.grab();
            QPainter painter(&pixmap);
            tool.paintOverlay(painter, canvas);
            painter.end();
            QVERIFY(pixmap.save(qEnvironmentVariable("WP_COLOUR_SHOTS") + "/gap.png"));
            tool.cancel();
            PaintTool::settings() = { };
        }
        QVERIFY(tool.applyAt({ 0, 0 }));
        QCOMPARE(doc.undoStack()->index(), index + 1);
        QCOMPARE(pixel(160, 120), qRgb(255, 0, 0));
        QCOMPARE(pixel(0, 0), 0u);
        doc.undoStack()->undo();
        QCOMPARE(pixel(160, 120), 0u);
        PaintTool::settings().extent = 2;
        QVERIFY(tool.applyAt({ -120, -100 }));
        QCOMPARE(pixel(160, 120), 0u);
        QCOMPARE(pixel(0, 0), qRgb(255, 0, 0));
        doc.undoStack()->undo();
        PaintTool::settings().extent = 1;
        PaintTool::settings().drag = 3;
        ToolEvent e;
        tool.press(e);
        e.viewPos.setX(20);
        tool.move(e);
        QCOMPARE(PaintTool::settings().tolerance, 44);
        tool.release(e);
        QVERIFY(fillops::AsyncQueue::instance().waitIdle());
        QCOMPARE(doc.undoStack()->index(), index + 1);
        QCOMPARE(pixel(160, 120), pixel(0, 0));
    }
    void vectorExtent()
    {
        Document doc;
        draw(doc);
        const auto uid = doc.currentLayerUid();
        doc.modifyLayer(uid, "Vector", [](Layer &l) {
            l.artMode[int(ArtLayer::Line)] = ArtMode::Vector;
            l.artMode[int(ArtLayer::Colour)] = ArtMode::Vector;
        });
        Drawing d = *doc.currentDrawing();
        VectorStroke border;
        border.uid = newUid();
        border.type = StrokeType::Invisible;
        border.closed = true;
        border.points = { { { -60, -40 } }, { { 60, -40 } }, { { 60, 40 } }, { { -60, 40 } } };
        auto &art = d.layer(ArtLayer::Line);
        art.bitmap = { };
        art.strokes.append(border);
        doc.setDrawing(uid, d, "Border");
        doc.undoStack()->clear();
        PaintTool tool(paintops::PaintMode::Paint);
        tool.setContext(&doc, nullptr, nullptr);
        doc.setCurrentColor(freeColor(Qt::red));
        auto fills = [&] { return doc.currentDrawing()->layer(ArtLayer::Colour).fills; };
        for (int extent : { 2, 1 }) {
            PaintTool::settings().extent = extent;
            QVERIFY(tool.applyAt({ 100, 0 }));
            QCOMPARE(fills().size(), 1);
            const auto path = fills().first().path;
            QVERIFY(path.contains({ 100, 0 }));
            QCOMPARE(path.contains({ 0, 0 }), extent == 1);
            QVERIFY(!path.contains({ 200, 0 }));
            QCOMPARE(doc.undoStack()->index(), 1);
            doc.undoStack()->undo();
            QVERIFY(fills().isEmpty());
        }
        auto &colour = d.layer(ArtLayer::Colour);
        for (int i = 0; i < 3; ++i) {
            FillRegion fill;
            fill.uid = newUid();
            fill.color = freeColor(QColor(15 + 20 * i, 20, 80));
            fill.path.addRect(-90 + i * 75, -20, 40, 40);
            colour.fills.append(fill);
        }
        doc.setDrawing(uid, d, "Blocks");
        QVERIFY(tool.applyAt({ -80, 0 }));
        QCOMPARE(fills()[0].color, doc.currentColor());
        QCOMPARE(fills()[1].color, doc.currentColor());
        QCOMPARE(fills()[2].color, colour.fills[2].color);
        doc.undoStack()->undo();
        QCOMPARE(fills()[1].color, colour.fills[1].color);
    }
    void speed()
    {
        constexpr int w = 3840, h = 2160;
        std::vector<std::uint32_t> source(w * h, 0);
        for (int y = 0; y < h; ++y)
            source[y * w + 100] = 0xff000000;
        std::vector<std::uint8_t> mask(w * h);
        int ok = 0;
        auto ns = wptest::bestNs(5, [&] {
            ok = wp_colour_fill(
                source.data(), source.size(), w, w * 5 + 1920, 24, 0, 0, mask.data());
        });
        QCOMPARE(ok, 1);
        QCOMPARE(mask[0], 0);
        QCOMPARE(mask.back(), 255);
        qInfo() << "4K fill ms" << ns / 1.e6;
        QVERIFY(ns / 1.e6 < wptest::perfLimitMs(50));
    }
    void models()
    {
        ColourSliders sliders;
        sliders.resize(275, 210);
        for (const auto m :
            { ColourSliders::Model::Lab, ColourSliders::Model::Lch, ColourSliders::Model::Cmyk }) {
            const QColor c(19, 130, 242);
            const auto back = ColourSliders::fromChannels(m, ColourSliders::toChannels(m, c));
            QCOMPARE(back.rgb(), c.rgb());
            sliders.setModel(m);
            sliders.setColour(QColor(255, 20, 0));
            shot(sliders, ColourSliders::modelNames().at(int(m)));
        }
        const auto safe = print::nearest(qRgb(255, 20, 0));
        QVERIFY(safe != qRgb(255, 20, 0));
        QCOMPARE(print::nearest(safe), safe);
    }
    void dropper()
    {
        Document doc;
        draw(doc);
        DropperTool dropper;
        dropper.setContext(&doc, nullptr, nullptr);
        DropperTool::settings().size = 31;
        const auto atEdge = dropper.sample(QPointF(-80, 0));
        QVERIFY(atEdge.valid && atEdge.color.red() > 80 && atEdge.color.red() < 240);
        DropperTool::settings().filter = 2;
        QCOMPARE(dropper.sample(QPointF(0, 0)).color.rgb(), QColor(Qt::white).rgb());
        doc.modifyLayer(doc.currentLayerUid(), "Reference", [](Layer &l) { l.reference = true; });
        QVERIFY(dropper.sample(QPointF(0, 0)).color.rgb() != QColor(Qt::white).rgb());
        auto f = std::unique_ptr<QWidget>(dropper.createOptionsWidget(nullptr));
        f->resize(300, 205);
        shot(*f, "dropper");
        QMainWindow window;
        auto *canvas = new CanvasView(&doc);
        window.setCentralWidget(canvas);
        window.resize(640, 480);
        window.show();
        canvas->resetView();
        ToolEvent event;
        event.stagePos = QPointF(36, -80);
        event.viewPos = canvas->stageToView().map(event.stagePos);
        dropper.press(event);
        if (qEnvironmentVariableIsSet("WP_COLOUR_SHOTS")) {
            auto pixmap = canvas->grab();
            QPainter painter(&pixmap);
            dropper.paintOverlay(painter, *canvas);
            painter.end();
            QVERIFY(pixmap.save(qEnvironmentVariable("WP_COLOUR_SHOTS") + "/loupe.png"));
        }
        PaintTool paint(paintops::PaintMode::Paint);
        paint.setContext(&doc, nullptr, nullptr);
        PaintTool::settings().drag = 3;
        PaintTool::settings().darkest = true;
        f.reset(paint.createOptionsWidget(nullptr));
        f->resize(300, 280);
        shot(*f, "fill");
        const auto proof = command("view.printEstimate");
        QVERIFY(proof.run);
        AppContext ctx { &doc, nullptr, canvas, nullptr, &window };
        proof.run(ctx);
        auto *overlay = canvas->findChild<QLabel *>("printEstimate");
        QVERIFY(overlay);
        QTRY_VERIFY_WITH_TIMEOUT(!overlay->pixmap().isNull(), 10000);
        shot(window, "print");
        proof.run(ctx);
        QVERIFY(!proof.checked(ctx));
    }
    void neighbours()
    {
        Document doc;
        doc.setCurrentColor(freeColor(QColor(60, 100, 220)));
        std::unique_ptr<QWidget> panel;
        const auto old = Preferences::instance()->value("colour/mixingPad");
        Preferences::instance()->setValue("colour/mixingPad", QImage());
        for (const auto &p : PanelRegistry::panels())
            if (p.id == "neighbours")
                panel.reset(p.create({ &doc }, nullptr));
        QVERIFY(panel);
        panel->resize(265, 360);
        panel->show();
        auto *pages = panel->findChild<QStackedWidget *>();
        auto *tabs = panel->findChild<kit::PillRow *>();
        QVERIFY(pages && tabs);
        for (int i = 0; i < 3; ++i) {
            tabs->setCurrent(i);
            emit tabs->picked(i);
            QCOMPARE(pages->currentIndex(), i);
            if (i < 2)
                shot(*panel, i == 0 ? "corners" : "near");
        }
        auto *pad = panel->findChild<QWidget *>("mixingPad");
        QVERIFY(pad);
        QApplication::processEvents();
        const auto first = pad->grab().toImage();
        QTest::mouseClick(pad, Qt::LeftButton);
        QVERIFY(pad->grab().toImage() != first);

        for (auto *b : panel->findChildren<QPushButton *>())
            if (b->text() == "Undo")
                b->click();
        QCOMPARE(pad->grab().toImage(), first);
        auto *tools = pages->currentWidget()->findChild<kit::PillRow *>();
        QVERIFY(tools);
        auto stroke = [&](QPoint a, QPoint b) {
            QTest::mousePress(pad, Qt::LeftButton, Qt::NoModifier, a);
            QTest::mouseMove(pad, b);
            QTest::mouseRelease(pad, Qt::LeftButton, Qt::NoModifier, b);
        };
        for (int x = 60; x <= 120; x += 10)
            stroke({ x, 52 }, { x - 20, 157 });
        doc.setCurrentColor(freeColor(QColor(255, 219, 20)));
        for (int x = 130; x <= 190; x += 10)
            stroke({ x, 68 }, { x - 20, 173 });
        tools->setCurrent(1);
        emit tools->picked(1);
        for (int y = 82; y <= 153; y += 12)
            stroke({ 70, y }, { 161, y - 15 });
        shot(*panel, "mix");
        const auto mixed = pad->grab().toImage();
        for (auto *b : panel->findChildren<QPushButton *>())
            if (b->text() == "Clear")
                b->click();
        QVERIFY(pad->grab().toImage() != mixed);
        for (auto *b : panel->findChildren<QPushButton *>())
            if (b->text() == "Undo")
                b->click();
        QCOMPARE(pad->grab().toImage(), mixed);
        Preferences::instance()->setValue("colour/mixingPad", old);
    }
    void cards_data()
    {
        QTest::addColumn<QString>("id");
        for (auto id : { "drawing.shade", "drawing.takeColours", "drawing.colourTransparent" })
            QTest::newRow(id) << QString(id);
    }
    void cards()
    {
        QFETCH(QString, id);
        Document doc;
        draw(doc);
        QMainWindow window;
        auto *canvas = new CanvasView(&doc);
        window.setCentralWidget(canvas);
        window.resize(920, 560);
        window.show();
        canvas->resetView();
        const AppContext ctx { &doc, nullptr, canvas, nullptr, &window };
        const auto cmd = command(id);
        QVERIFY(cmd.run && cmd.enabled(ctx));
        const auto original = doc.currentLayerUid();
        cmd.run(ctx);
        auto *card = window.findChild<QWidget *>("colourCard");
        auto *apply = window.findChild<QPushButton *>("colourApply");
        QVERIFY(card && apply);
        QTemporaryDir dir;
        if (id == "drawing.takeColours") {
            const QString ref = dir.filePath("ref.png");
            QImage sample(30, 30, QImage::Format_RGB32);
            sample.fill(QColor(151, 82, 171));
            QVERIFY(sample.save(ref));
            QMimeData mime;
            mime.setUrls({ QUrl::fromLocalFile(ref) });
            QDragEnterEvent enter(
                { 10, 10 }, Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(card, &enter);
            QDropEvent drop(QPointF(10, 10), Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(card, &drop);
        }
        QTRY_VERIFY_WITH_TIMEOUT(apply->isEnabled(), 15000);
        shot(window, id);
        QCOMPARE(doc.undoStack()->index(), 0);
        apply->click();
        QCOMPARE(doc.undoStack()->index(), 1);
        const auto &image = doc.currentDrawing()->layer(ArtLayer::Line).bitmap.image();
        if (id == "drawing.colourTransparent")
            QCOMPARE(qAlpha(image.pixel(0, 0)), 0);
        else if (id == "drawing.shade")
            QCOMPARE(doc.currentLayer()->blend, BlendMode::Multiply);
        else
            QVERIFY(image.pixel(0, 0) != qRgb(255, 255, 255));
        QTemporaryDir save;
        const auto path = save.filePath("colour.wpro");
        QString error;
        QVERIFY2(io::saveScene(doc.scene(), path, &error), qPrintable(error));
        auto copy = io::loadScene(path, &error);
        QVERIFY2(copy, qPrintable(error));
        QVERIFY(copy->findLayer(doc.currentLayerUid()));
        doc.undoStack()->undo();
        QVERIFY(doc.scene().findLayer(original)->visible);
    }
};
QTEST_MAIN(TestColourTools)
#include "tst_colour_tools.moc"
