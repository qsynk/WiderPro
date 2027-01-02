// What a person sees in each kind of project: the menus, the bar above the
// canvas and the Layers panel in little room.
#include "agent/Wpl.h"
#include "app/ActionManager.h"
#include "app/MainWindow.h"
#include "app/PlaybackController.h"
#include "canvas/CanvasView.h"
#include "panels/PanelRegistry.h"
#include "tools/ToolManager.h"
#include "app/MenuFit.h"
#include "app/Preferences.h"
#include "app/shell/QuickBar.h"
#include "core/Document.h"
#include "panels/layers/InstanceThumbnail.h"
#include "panels/layers/LayersPanel.h"
#include "panels/layers/SubLayersWidget.h"

#include <QMenu>
#include <QMenuBar>
#include <QScrollBar>
#include <QStandardPaths>
#include <QTest>
#include <QToolButton>

using namespace wp;

namespace {

// The words a menu shows when it is open, submenus included.
void collect(QMenu *menu, QStringList *out)
{
    emit menu->aboutToShow();
    const QList<QAction *> actions = menu->actions();
    QList<QMenu *> subs;
    for (QAction *a : actions) {
        if (!a->isVisible() || a->isSeparator())
            continue;
        *out << a->text().remove(QLatin1Char('&'));
        if (a->menu())
            subs << a->menu();
    }
    emit menu->aboutToHide();
    for (QMenu *sub : std::as_const(subs))
        collect(sub, out);
}

QStringList menuWords(MainWindow &w)
{
    QStringList out;
    for (QAction *top : w.findChild<QMenuBar *>()->actions())
        if (top->isVisible()) {
            out << top->text().remove(QLatin1Char('&'));
            collect(top->menu(), &out);
        }
    return out;
}

void make(MainWindow &w, ProjectKind kind)
{
    w.document()->setProjectKind(kind);
    QCoreApplication::processEvents();
}

} // namespace

class TestModes : public QObject {
    Q_OBJECT

private slots:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        Preferences::instance()->settings().clear();
    }

    void menusKeepToTheKindOfProject()
    {
        MainWindow w;
        w.resize(1600, 900);
        make(w, ProjectKind::Animation);
        QStringList words = menuWords(w);
        QVERIFY(words.contains(QStringLiteral("Timeline")));
        QVERIFY(words.contains(QStringLiteral("Onion Skin")));
        QVERIFY(!words.contains(QStringLiteral("Present")));

        for (ProjectKind kind : { ProjectKind::Illustration, ProjectKind::Webtoon, ProjectKind::Slides }) {
            make(w, kind);
            words = menuWords(w);
            QStringList tops;
            for (const QAction *top : w.findChild<QMenuBar *>()->actions())
                if (top->isVisible())
                    tops << top->text().remove(QLatin1Char('&'));
            QVERIFY(!tops.contains(QStringLiteral("Timeline")));
            QVERIFY(!tops.contains(QStringLiteral("Animation")));
            const QRegularExpression film(
                QStringLiteral("frame|onion|timesheet|keyframe|camera|\\bcels?\\b"),
                QRegularExpression::CaseInsensitiveOption);
            const QStringList left = words.filter(film);
            // The Window menu keeps every panel and page; an effect and a view
            // command keep their names.
            QStringList odd;
            const QStringList known { QStringLiteral("Camera"), QStringLiteral("Onion Skin"),
                QStringLiteral("Frame Drawing"), QStringLiteral("Cel Shading"),
                QStringLiteral("Timesheet"), QStringLiteral("Timesheet Page") };
            for (const QString &text : left)
                if (!known.contains(text) && !text.startsWith(QLatin1String("Assign")))
                    odd << text;
            QVERIFY2(odd.isEmpty(),
                qPrintable(projectKindId(kind) + QStringLiteral(": ") + odd.join(QStringLiteral(" | "))));
            QCOMPARE(words.contains(QStringLiteral("Present")), kind == ProjectKind::Slides);
        }
        // Closed menus leave every shortcut working.
        QAction *play = w.findChild<QAction *>(QStringLiteral("anim.play"));
        QVERIFY(play && play->isVisible() && !play->shortcut().isEmpty());
    }

    void presentIsOneClickAwayInSlidesOnly()
    {
        MainWindow w;
        w.resize(1600, 900);
        w.show();
        auto button = [&w]() {
            return w.findChild<QuickBar *>()->findChild<QToolButton *>(QStringLiteral("actions/play"));
        };
        make(w, ProjectKind::Slides);
        QVERIFY(button()->isVisible());
        make(w, ProjectKind::Illustration);
        QVERIFY(!button()->isVisible());
    }

    void symbolsHaveAPicture()
    {
        MainWindow w;
        w.resize(1600, 900);
        make(w, ProjectKind::Animation);
        Document *doc = w.document();
        QVERIFY(!agent::draw(*doc, QStringLiteral("ly+ Wing vec\ncol #c06040\nR 400 400 200 200\nsym+ Butterfly"), nullptr).error);
        const Layer *layer = doc->currentLayer();
        QVERIFY(layer && layer->type == LayerType::Instance);
        const QImage picture = ownThumbnail(doc->scene(), *layer, 0, QSize(48, 32), Qt::white);
        QCOMPARE(picture.size(), QSize(48, 32));
        QVERIFY(picture.pixelColor(24, 16).red() > 150 && picture.pixelColor(24, 16).blue() < 100);
        // So has a 3D scene, also where the camera has moved away.
        QVERIFY(!agent::draw(*doc, QStringLiteral("3d add cube"), nullptr).error);
        const Layer *solid = nullptr;
        for (const Layer *l : doc->scene().layersInOrder())
            if (l->type == LayerType::Generator)
                solid = l;
        QVERIFY(solid);
        const QImage box = ownThumbnail(doc->scene(), *solid, 0, QSize(48, 32), Qt::white);
        QCOMPARE(box.size(), QSize(48, 32));
        QVERIFY(box.pixelColor(24, 16) != QColor(Qt::white));
    }

    void noShortcutIsDoubled()
    {
        MainWindow w;
        QHash<QString, QString> taken;
        QStringList doubled;
        for (const auto &info : ActionManager::instance()->all())
            for (const QKeySequence &key : info.action->shortcuts()) {
                if (key.isEmpty())
                    continue;
                const QString text = key.toString();
                if (taken.contains(text) && taken.value(text) != info.id)
                    doubled << text + QStringLiteral(": ") + taken.value(text) + QStringLiteral(" and ") + info.id;
                taken.insert(text, info.id);
            }
        QVERIFY2(doubled.isEmpty(), qPrintable(doubled.join(QStringLiteral("; "))));
    }

    // At the narrowest column nothing is cut off or scrolls across, and every
    // picture button says what it does.
    void panelsFitTheNarrowColumn()
    {
        MainWindow w;
        w.resize(1600, 900);
        make(w, ProjectKind::Animation);
        w.show();
        // Sheets and curves are wide by their nature and scroll.
        const QStringList wide { QStringLiteral("timeline"), QStringLiteral("timesheet"),
            QStringLiteral("xsheet"), QStringLiteral("functions") };
        QStringList faults;
        AppContext ctx;
        ctx.doc = w.document();
        ctx.tools = w.findChild<ToolManager *>();
        ctx.canvas = w.findChild<CanvasView *>();
        ctx.window = &w;
        ctx.playback = w.findChild<PlaybackController *>();
        for (const PanelInfo &info : PanelRegistry::panels()) {
            if (wide.contains(info.id))
                continue;
            std::unique_ptr<QWidget> panel(info.create(ctx, nullptr));
            panel->resize(240, 700);
            panel->show();
            QCoreApplication::processEvents();
            if (panel->minimumSizeHint().width() > 240)
                faults << QStringLiteral("%1 needs %2 px").arg(info.id).arg(panel->minimumSizeHint().width());
            for (QScrollBar *bar : panel->findChildren<QScrollBar *>())
                // A table of figures may scroll; nothing else.
                if (info.id != QLatin1String("renderprofiler") && bar->orientation() == Qt::Horizontal
                    && bar->isVisible() && bar->maximum() > 0)
                    faults << info.id + QStringLiteral(" scrolls across");
            for (QAbstractButton *b : panel->findChildren<QAbstractButton *>())
                if (b->isVisible() && b->text().isEmpty() && b->toolTip().isEmpty()
                    && qobject_cast<QToolButton *>(b))
                    faults << info.id + QStringLiteral(": button without tooltip ") + b->objectName();
        }
        for (QToolButton *b : w.findChild<QuickBar *>()->findChildren<QToolButton *>())
            if (b->isVisible() && b->text().isEmpty() && b->toolTip().isEmpty()
                && !(b->defaultAction() && !b->defaultAction()->toolTip().isEmpty()))
                faults << QStringLiteral("bar: ") + b->objectName();
        faults.removeDuplicates();
        QVERIFY2(faults.isEmpty(), qPrintable(faults.join(QStringLiteral("; "))));
    }

    void layersComeBeforeSubLayers()
    {
        Document doc;
        AppContext ctx;
        ctx.doc = &doc;
        LayersPanel panel(ctx);
        panel.resize(262, 600);
        panel.show();
        QVERIFY(QTest::qWaitForWindowExposed(&panel));
        QVERIFY(panel.subLayers()->showsList());
        panel.resize(262, 320);
        QVERIFY(!panel.subLayers()->showsList());
        QVERIFY(panel.subLayers()->isExpanded()); // The wish stays
        panel.resize(262, 600);
        QVERIFY(panel.subLayers()->showsList());
    }
};

QTEST_MAIN(TestModes)
#include "tst_modes.moc"
