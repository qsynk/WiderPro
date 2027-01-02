// Going to each workspace and opening each panel with a project of 300 layers,
// the repaint included. Times are processor time, as other programs share the
// cores. Also that what is kept from one painting to the next stays right.

#include "PerfSupport.h"

#include "app/MainWindow.h"
#include "app/Preferences.h"
#include "app/Theme.h"
#include "app/shell/PageManager.h"
#include "core/Document.h"
#include "core/Scene.h"
#include "panels/PanelRegistry.h"
#include "widgets/kit/Kit.h"

#include <QApplication>
#include <QPainter>
#include <QStandardPaths>
#include <QTest>
#include <QUndoStack>

#include <algorithm>
#include <ctime>

using namespace wp;

namespace {

// Processor time of `fn` and of the repaint it asks for, in ms.
template <class F>
double cost(F &&fn)
{
    const std::clock_t before = std::clock();
    fn();
    QApplication::sendPostedEvents();
    QApplication::processEvents();
    return (std::clock() - before) * 1000.0 / CLOCKS_PER_SEC;
}

void manyLayers(Document &doc, int layers)
{
    QVector<Uid> ids { doc.currentLayerUid() };
    while (ids.size() < layers)
        ids << doc.addLayer(LayerType::Drawing)->uid;
    for (int i = 0; i < ids.size(); ++i) {
        const QString name = doc.createDrawing(ids[i], 0);
        VectorStroke stroke;
        stroke.uid = newUid();
        stroke.width = 5;
        for (int n = 0; n < 10; ++n)
            stroke.points.push_back({ { -800.0 + i * 5 + n * 20, -400.0 + i * 2 + (n % 3) * 30 }, 1.0 });
        doc.scene().findLayer(ids[i])->drawings.at(name).layer(ArtLayer::Line).strokes.push_back(stroke);
    }
    doc.setCurrentLayer(ids[layers / 2]);
    doc.notifyLayersChanged();
}

} // namespace

class TestOpenSpeed : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { QStandardPaths::setTestModeEnabled(true); }

    // Icons are kept as pictures between paintings; the size of the interface
    // and of the controls is read once. Both must follow a change.
    void keptThingsFollowChanges()
    {
        const QIcon icon = wp::icon(QStringLiteral("actions/play"));
        const auto painted = [&](int side) {
            QImage img(40, 40, QImage::Format_ARGB32_Premultiplied);
            img.fill(Qt::white);
            QPainter p(&img);
            icon.paint(&p, QRect(2, 2, side, side));
            return img;
        };
        const QImage first = painted(16);
        QCOMPARE(painted(16), first); // The kept one
        QVERIFY(painted(32) != first);
        QCOMPARE(painted(16), first);
        Preferences *prefs = Preferences::instance();
        const int row = kit::rowHeight();
        prefs->setUiScale(1.5);
        QVERIFY(kit::rowHeight() > row);
        prefs->setUiScale(1.0);
        QCOMPARE(kit::rowHeight(), row);
        kit::setTouch(true);
        QVERIFY(kit::rowHeight() > row);
        kit::setTouch(false);
        QCOMPARE(kit::rowHeight(), row);
    }

    void workspacesAndPanels()
    {
        MainWindow window;
        window.resize(1920, 1080);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        Document &doc = *window.context().doc;
        manyLayers(doc, 300);
        QTest::qWait(600);
        double worst = 0;
        QString which;
        const auto note = [&](const QString &what, double ms) {
            qInfo("%-28s %6.1f ms", qPrintable(what), ms);
            if (ms > worst) {
                worst = ms;
                which = what;
            }
        };
        for (int round = 0; round < 2; ++round)
            for (const PageDef &page : PageManager::builtinPages()) {
                const double ms = cost([&] {
                    window.switchPage(page.id);
                    window.repaint();
                });
                note((round ? "again " : "first ") + page.id, ms);
                QTest::qWait(30);
            }
        window.switchPage(QStringLiteral("animate"));
        QTest::qWait(100);
        for (const PanelInfo &panel : PanelRegistry::panels()) {
            const double ms = cost([&] {
                window.showPanel(panel.id);
                window.repaint();
            });
            note("panel " + panel.id, ms);
            QTest::qWait(30);
        }
        qInfo("slowest: %s, %.1f ms", qPrintable(which), worst);
        QVERIFY2(worst < wptest::perfLimitMs(250), qPrintable(which));
        doc.undoStack()->setClean();
    }
};

QTEST_MAIN(TestOpenSpeed)
#include "tst_open_speed.moc"
