// Regression tests for the UI audit fixes.
#include "app/PlaybackController.h"
#include "app/Preferences.h"
#include "app/shell/TopBar.h"
#include "core/Document.h"
#include "panels/guides/GuidesPanel.h"
#include "panels/layers/LayersPanel.h"
#include "panels/layers/TagColours.h"
#include "panels/properties/LayerPropertiesPanel.h"
#include "widgets/colour/SwatchView.h"

#include <QComboBox>
#include <QElapsedTimer>
#include <QKeyEvent>
#include <QListWidget>
#include <QMenuBar>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QToolButton>
#include <QUndoStack>
#include <memory>

using namespace wp;

namespace {
bool overrideAccepted(QWidget *w, int key, Qt::KeyboardModifiers mods)
{
    QKeyEvent ev(QEvent::ShortcutOverride, key, mods);
    ev.ignore();
    QCoreApplication::sendEvent(w, &ev);
    return ev.isAccepted();
}
} // namespace

class TstUiFixes : public QObject {
    Q_OBJECT

private:
    std::unique_ptr<QTemporaryDir> m_settingsDir; // Freed with the test object

private slots:
    void initTestCase()
    {
        m_settingsDir.reset(new QTemporaryDir);
        auto *dir = m_settingsDir.get();
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, dir->path());
    }

    void lockedGuideKeepsName()
    {
        Document doc;
        AppContext ctx;
        ctx.doc = &doc;
        GuidesPanel panel(ctx);
        const Uid uid = panel.addGuide(Guide::Type::SquareGrid);
        panel.modifySelected(QStringLiteral("Lock"), [](Guide &g) { g.locked = true; });
        const QString before = doc.scene().guides.last().name;
        auto *list = panel.findChild<QListWidget *>();
        QVERIFY(list);
        QListWidgetItem *it = list->item(list->count() - 1);
        QVERIFY(it->text().contains(QStringLiteral("locked")));
        it->setCheckState(Qt::Unchecked);
        const Guide &g = doc.scene().guides.last();
        QCOMPARE(g.uid, uid);
        QVERIFY(!g.enabled);
        QCOMPARE(g.name, before);
        QVERIFY(!g.name.contains(QStringLiteral("locked")));
    }

    void preferencesBehaviour()
    {
        Preferences *p = Preferences::instance();
        // Library folder reset falls back to the default, not "".
        p->setLibraryFolder(QStringLiteral("/tmp/somewhere"));
        p->setLibraryFolder({});
        QVERIFY(!p->libraryFolder().isEmpty());

        // setSceneDefaults emits changed even when only an early field differs.
        p->setSceneDefaults(1920, 1080, 24.0, 48);
        QSignalSpy spy(p, &Preferences::changed);
        p->setSceneDefaults(1280, 1080, 24.0, 48);
        QVERIFY(spy.count() >= 1);
        QCOMPARE(p->defaultWidth(), 1280);
        spy.clear();
        p->setOnionColors(QColor(1, 2, 3), p->onionNextColor());
        QVERIFY(spy.count() >= 1);

        // The cached pressure curve follows changes.
        p->setPressureCurve(ResponseCurve::linear());
        const double linear = p->mapPressure(0.5);
        p->setPressureCurve(ResponseCurve({ { 0, 0 }, { 0.9, 0.05 }, { 1, 1 } }));
        QVERIFY(p->mapPressure(0.5) < linear - 0.1);
    }

    void speedChangeKeepsPlayhead()
    {
        Document doc;
        const Scene &s = doc.scene();
        doc.setSceneSettings(s.width, s.height, 24.0, 2000, s.backgroundColor);
        PlaybackController pb(&doc);
        pb.setLoop(true);
        pb.play();
        QTest::qWait(500);
        const int f0 = doc.currentFrame();
        QVERIFY(f0 > 3);
        pb.setSpeed(4.0);
        QElapsedTimer waited;
        waited.start();
        QTest::qWait(60);
        // Frames that may legitimately pass at 4x in the time actually waited
        // (qWait can overshoot a lot on a loaded machine), plus the old margin.
        const int allowed = int(waited.elapsed() * 24.0 * 4.0 / 1000.0) + 25;
        QVERIFY2(doc.currentFrame() < f0 + allowed, qPrintable(QString::number(doc.currentFrame())));
        QVERIFY(doc.currentFrame() >= f0);
        pb.stop();
    }

    void topBarDoesNotOverlap()
    {
        TopBar bar;
        for (const char *m : { "&File", "&Edit", "&View", "&Layer", "&Scene", "&Window", "&Help" })
            bar.menuBar()->addMenu(QString::fromLatin1(m));
        bar.setPages({ { QStringLiteral("a"), QStringLiteral("Draw"), {}, {} },
            { QStringLiteral("b"), QStringLiteral("Animate"), {}, {} },
            { QStringLiteral("c"), QStringLiteral("Timesheet"), {}, {} },
            { QStringLiteral("d"), QStringLiteral("Paint"), {}, {} },
            { QStringLiteral("e"), QStringLiteral("Composite"), {}, {} },
            { QStringLiteral("f"), QStringLiteral("Export"), {}, {} } });
        bar.setCutText(QStringLiteral("A fairly long scene name"), QStringLiteral("C001 24fps"));
        bar.setPaletteHint(QStringLiteral("Ctrl+Shift+P"));
        for (int w : { 1200, 900, 640 }) {
            bar.resize(w, 40);
            bar.show();
            QList<QWidget *> ws;
            for (QWidget *c : bar.findChildren<QWidget *>(QString(), Qt::FindDirectChildrenOnly))
                if (c->isVisibleTo(&bar) && c->width() > 0)
                    ws << c;
            QVERIFY(ws.size() >= 6);
            for (int i = 0; i < ws.size(); ++i)
                for (int j = i + 1; j < ws.size(); ++j)
                    QVERIFY2(!ws[i]->geometry().intersects(ws[j]->geometry()),
                        qPrintable(QStringLiteral("w=%1 %2 vs %3")
                                .arg(w)
                                .arg(ws[i]->metaObject()->className(),
                                    ws[j]->metaObject()->className())));
        }
    }

    void tagColoursShared()
    {
        Document doc;
        AppContext ctx;
        ctx.doc = &doc;
        LayerPropertiesPanel panel(ctx);
        auto *combo = panel.findChild<QComboBox *>();
        // The tag combo is the one whose first entry is "None".
        QComboBox *tag = nullptr;
        for (auto *c : panel.findChildren<QComboBox *>())
            if (c->count() == layerTagColours().size() + 1 && !c->itemData(0).value<QColor>().isValid())
                tag = c;
        Q_UNUSED(combo);
        QVERIFY(tag);
        for (int i = 1; i < tag->count(); ++i)
            QCOMPARE(tag->itemData(i).value<QColor>(), layerTagColours().at(i - 1).colour);
    }

    void shortcutOverrideNeedsPlainKeys()
    {
        LayerTreeView tree;
        QVERIFY(overrideAccepted(&tree, Qt::Key_Delete, Qt::NoModifier));
        QVERIFY(!overrideAccepted(&tree, Qt::Key_Return, Qt::ControlModifier));
        SwatchView sw;
        QVERIFY(overrideAccepted(&sw, Qt::Key_Backspace, Qt::NoModifier));
        QVERIFY(!overrideAccepted(&sw, Qt::Key_Delete, Qt::ControlModifier));
    }
};

QTEST_MAIN(TstUiFixes)
#include "tst_ui_fixes.moc"
