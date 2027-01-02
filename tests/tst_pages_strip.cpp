// The webtoon strip under the hand: higher and lower parts, reading with keys,
// bar and fingers, and lines that run over the edge of a part.

#include "canvas/CanvasView.h"
#include "canvas/PagePictures.h"
#include "canvas/StripControls.h"
#include "core/Document.h"
#include "core/Pages.h"
#include "core/Scene.h"
#include "tools/ToolManager.h"

#include <QTest>
#include <QUndoStack>

using namespace wp;

namespace {

struct Strip {
    Document doc;
    std::unique_ptr<CanvasView> view;
    std::unique_ptr<ToolManager> tools;

    explicit Strip(int parts)
    {
        auto scene = Scene::createDefault();
        scene->kind = ProjectKind::Webtoon;
        scene->width = 400;
        scene->height = 500;
        doc.resetScene(std::move(scene));
        for (int i = 1; i < parts; ++i)
            doc.addPage(i - 1);
        doc.goToPage(0);
        view = std::make_unique<CanvasView>(&doc);
        tools = std::make_unique<ToolManager>(&doc, view.get());
        view->setToolManager(tools.get());
        view->resize(600, 800);
        view->show();
        QVERIFY2(QTest::qWaitForWindowExposed(view.get()), "window");
        view->resetView();
    }
    QImage settled()
    {
        view->grab();
        view->pagePictures()->finish();
        QTest::qWait(200);
        return view->grab().toImage();
    }
    // A line drawn with the mouse, in view coordinates.
    void draw(const QPoint &from, const QPoint &to)
    {
        QTest::mousePress(view.get(), Qt::LeftButton, {}, from);
        for (int i = 1; i <= 20; ++i) {
            const QPointF at = from + QPointF(to - from) * (i / 20.0);
            QMouseEvent e(QEvent::MouseMove, at, view->mapToGlobal(at), Qt::NoButton, Qt::LeftButton, {});
            QCoreApplication::sendEvent(view.get(), &e);
        }
        QTest::mouseRelease(view.get(), Qt::LeftButton, {}, to);
    }
    bool dark(const QImage &img, int x, int y) const
    {
        const qreal k = img.devicePixelRatio();
        for (int dx = -3; dx <= 3; ++dx)
            if (qGray(img.pixel(int((x + dx) * k), int(y * k))) < 110)
                return true;
        return false;
    }
};

} // namespace

class TestPagesStrip : public QObject {
    Q_OBJECT
private slots:
    // A timeline that opens or closes below must not push the page down or up.
    void theUpperEdgeStaysWhenTheCanvasGetsHigher()
    {
        Strip s(3);
        const QPointF at = s.view->mapToStage({ 300, 24 });
        for (const int height : { 420, 900, 800 }) {
            s.view->resize(600, height);
            QTRY_COMPARE(s.view->height(), height);
            QVERIFY(QLineF(s.view->mapToStage({ 300, 24 }), at).length() < 0.01);
        }
        // Wider: still in the middle.
        s.view->resize(900, 800);
        QTRY_COMPARE(s.view->width(), 900);
        QVERIFY(QLineF(s.view->mapToStage({ 450, 24 }), at).length() < 0.01);
    }

    void gripMakesThePartHigher()
    {
        Strip s(3);
        QCOMPARE(s.view->zoom(), 1.0);
        StripControls *strip = s.view->stripControls();
        const QRectF grip = strip->grip();
        QVERIFY(!grip.isEmpty());
        QCOMPARE(grip.center().y(), 24.0 + 500);
        const int steps = s.doc.undoStack()->count();
        const QPoint at = grip.center().toPoint();
        QTest::mousePress(s.view.get(), Qt::LeftButton, {}, at);
        QTest::mouseMove(s.view.get(), at + QPoint(0, 100));
        QMouseEvent move(QEvent::MouseMove, at + QPointF(0, 150), at, Qt::NoButton, Qt::LeftButton, {});
        QCoreApplication::sendEvent(s.view.get(), &move);
        QCOMPARE(strip->dragHeight(), 650); // Readable while dragging
        QCOMPARE(s.doc.scene().height, 500);
        QTest::mouseRelease(s.view.get(), Qt::LeftButton, {}, at + QPoint(0, 150));
        QCOMPARE(s.doc.scene().height, 650);
        QCOMPARE(s.doc.undoStack()->count(), steps + 1);
        QCOMPARE(pages::strip(s.doc.scene())[1].rect.top(), pages::strip(s.doc.scene())[0].rect.bottom());
        QCOMPARE(strip->grip().center().y(), 24.0 + 650);
        s.doc.undoStack()->undo();
        QCOMPARE(s.doc.scene().height, 500);
    }

    void keysAndBarReadTheStrip()
    {
        Strip s(12);
        const auto top = [&] { return s.view->mapToView(pages::strip(s.doc.scene())[0].rect.topLeft()).y(); };
        QCOMPARE(top(), 24.0);
        const int frame = s.doc.currentFrame();
        QTest::keyClick(s.view.get(), Qt::Key_PageDown);
        QTRY_COMPARE_WITH_TIMEOUT(qRound(top()), qRound(24 - 800 * 0.85), 3000);
        QTest::keyClick(s.view.get(), Qt::Key_PageUp);
        QTRY_COMPARE_WITH_TIMEOUT(qRound(top()), 24, 3000);
        QTest::keyClick(s.view.get(), Qt::Key_End);
        const double bottom = s.view->mapToView(pages::strip(s.doc.scene()).last().rect.bottomLeft()).y();
        QCOMPARE(qRound(bottom), 800 - 24);
        QTest::keyClick(s.view.get(), Qt::Key_Home);
        QCOMPARE(qRound(top()), 24);
        QCOMPARE(s.doc.currentFrame(), frame);

        StripControls *strip = s.view->stripControls();
        const QPoint from = strip->thumb().center().toPoint();
        QTest::mousePress(s.view.get(), Qt::LeftButton, {}, from);
        const QPointF half(from.x(), strip->bar().center().y());
        QMouseEvent move(QEvent::MouseMove, half, half, Qt::NoButton, Qt::LeftButton, {});
        QCoreApplication::sendEvent(s.view.get(), &move);
        QTest::mouseRelease(s.view.get(), Qt::LeftButton, {}, half.toPoint());
        QVERIFY2(s.view->pagesInView().first >= 4 && s.view->pagesInView().first <= 7,
            qPrintable(QString::number(s.view->pagesInView().first)));
        QCOMPARE(s.doc.currentPage(), 0); // Reading changes nothing
        QVERIFY(!s.doc.currentDrawing()); // Nor draws
    }

    void linesRunOverTheEdge_data()
    {
        QTest::addColumn<QString>("tool");
        QTest::newRow("vector pencil") << "pencil";
        QTest::newRow("brush") << "brush";
    }
    void linesRunOverTheEdge()
    {
        QFETCH(QString, tool);
        Strip s(2);
        s.tools->setCurrentTool(tool);
        // From the first part into the second, and one from the second up.
        s.draw({ 250, 480 }, { 250, 580 });
        s.draw({ 350, 560 }, { 350, 470 });
        QCOMPARE(s.doc.currentPage(), 1);
        QImage img = s.settled(); // The second part is edited: the first one's line lies on it
        QVERIFY(s.dark(img, 250, 500));
        QVERIFY(s.dark(img, 250, 560));
        QVERIFY(s.dark(img, 350, 490));
        s.view->showPage(0);
        s.view->resetView();
        img = s.settled(); // And the other way round
        QVERIFY(s.dark(img, 250, 500));
        QVERIFY(s.dark(img, 250, 560));
        QVERIFY(s.dark(img, 350, 490));
        QVERIFY(s.dark(img, 350, 545));

        // The eraser takes away what ran over, starting on its own part.
        s.tools->setCurrentTool("eraser");
        s.draw({ 220, 490 }, { 280, 490 });
        s.draw({ 280, 550 }, { 220, 550 }); // On the second part: nothing of the first
        QCOMPARE(s.doc.currentPage(), 1);
        s.view->showPage(0);
        s.view->resetView();
        s.draw({ 250, 470 }, { 250, 590 });
        img = s.settled();
        QVERIFY(!s.dark(img, 250, 560));
        QVERIFY(!s.dark(img, 250, 505));
    }

    void twoFingersScrollAndZoomOneDraws()
    {
        Strip s(8);
        s.tools->setCurrentTool("pencil");
        std::unique_ptr<QPointingDevice> screen(QTest::createTouchDevice());
        QWidget *w = s.view.get();
        QTest::touchEvent(w, screen.get()).press(0, { 200, 100 }, w);
        QTest::touchEvent(w, screen.get()).move(0, { 260, 140 }, w);
        QTest::touchEvent(w, screen.get()).release(0, { 300, 160 }, w);
        QVERIFY(s.doc.currentDrawing()); // One finger draws
        const auto top = [&] { return s.view->mapToView(pages::strip(s.doc.scene())[0].rect.topLeft()).y(); };
        const double before = top();
        const int steps = s.doc.undoStack()->index();
        QTest::touchEvent(w, screen.get()).press(0, { 200, 600 }, w);
        QTest::touchEvent(w, screen.get()).move(0, { 200, 600 }, w).press(1, { 400, 600 }, w);
        QTest::touchEvent(w, screen.get()).move(0, { 200, 300 }, w).move(1, { 400, 300 }, w);
        QTest::touchEvent(w, screen.get()).release(0, { 200, 300 }, w).release(1, { 400, 300 }, w);
        QVERIFY(std::abs(top() - (before - 300)) < 2);
        QCOMPARE(s.doc.undoStack()->index(), steps); // Nothing was drawn under the fingers
        const double zoom = s.view->zoom();
        QTest::touchEvent(w, screen.get()).press(0, { 250, 400 }, w);
        QTest::touchEvent(w, screen.get()).move(0, { 250, 400 }, w).press(1, { 350, 400 }, w);
        QTest::touchEvent(w, screen.get()).move(0, { 200, 400 }, w).move(1, { 400, 400 }, w);
        QTest::touchEvent(w, screen.get()).release(0, { 200, 400 }, w).release(1, { 400, 400 }, w);
        QVERIFY(std::abs(s.view->zoom() - zoom * 2) < 0.05);
    }
};

QTEST_MAIN(TestPagesStrip)
#include "tst_pages_strip.moc"
