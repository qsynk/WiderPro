// The interface building blocks and the panels around the canvas.

#include "app/Preferences.h"
#include "app/Theme.h"
#include "app/shell/PanelHost.h"
#include "app/shell/QuickBar.h"
#include "widgets/OptionsForm.h"
#include "widgets/kit/InlineEdit.h"
#include "widgets/kit/Kit.h"
#include "widgets/kit/Panel.h"

#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QJsonArray>
#include <QLabel>
#include <QLineEdit>
#include <QPointer>
#include <QSignalSpy>
#include <QTest>
#include <QVBoxLayout>

using namespace wp;

namespace {

// Counts how often a panel is made.
int g_made = 0;

PanelInfo info(const char *id, Qt::DockWidgetArea area = Qt::RightDockWidgetArea)
{
    PanelInfo i;
    i.id = QString::fromLatin1(id);
    i.title = id;
    i.area = area;
    i.create = [id](const AppContext &, QWidget *parent) -> QWidget * {
        ++g_made;
        return new QLabel(QString::fromLatin1(id), parent);
    };
    return i;
}

QJsonObject groupOf(const QStringList &ids, bool folded = false)
{
    return { { "ids", QJsonArray::fromStringList(ids) }, { "current", ids.first() },
        { "folded", folded } };
}

void drag(QWidget *w, QPoint from, QPoint to)
{
    QTest::mousePress(w, Qt::LeftButton, {}, from);
    for (int i = 1; i <= 8; ++i)
        QTest::mouseMove(w, from + (to - from) * i / 8);
    QTest::mouseRelease(w, Qt::LeftButton, {}, to);
}

} // namespace

class TstKit : public QObject {
    Q_OBJECT

private slots:
    void initTestCase()
    {
        Theme::apply(QStringLiteral("dark"));
        kit::setAnimated(false);
    }

    void sliderDragsTypesAndResets()
    {
        kit::SliderBar s(QStringLiteral("Size"), 0, 100, 20, 0);
        s.resize(200, kit::rowHeight());
        s.show();
        QVERIFY(QTest::qWaitForWindowExposed(&s));
        QSignalSpy changed(&s, &kit::SliderBar::valueChanged);
        QSignalSpy finished(&s, &kit::SliderBar::editingFinished);

        // Half the width is half the range, from wherever the drag starts.
        QTest::mousePress(&s, Qt::LeftButton, {}, QPoint(150, 10));
        QTest::mouseMove(&s, QPoint(154, 10));
        QTest::mouseMove(&s, QPoint(250, 10));
        QTest::mouseRelease(&s, Qt::LeftButton, {}, QPoint(250, 10));
        QCOMPARE(s.value(), 70.0);
        QVERIFY(changed.count() > 0);
        QCOMPARE(finished.count(), 1);

        // A click opens the text field. A comma is fine, and so is the unit.
        s.setSuffix(QStringLiteral(" px"));
        QTest::mouseClick(&s, Qt::LeftButton, {}, QPoint(60, 10));
        auto *edit = s.findChild<QLineEdit *>();
        QVERIFY(edit);
        edit->setText(QStringLiteral("33,4 px"));
        QTest::keyClick(edit, Qt::Key_Return);
        QCOMPARE(s.value(), 33.0);
        QTRY_VERIFY(!s.findChild<QLineEdit *>());

        // Nonsense keeps the value; more than the maximum stops there.
        s.edit();
        s.findChild<QLineEdit *>()->setText(QStringLiteral("abc"));
        QTest::keyClick(s.findChild<QLineEdit *>(), Qt::Key_Return);
        QCOMPARE(s.value(), 33.0);
        s.edit();
        QTRY_COMPARE(s.findChildren<QLineEdit *>().size(), 1);
        s.findChild<QLineEdit *>()->setText(QStringLiteral("900"));
        QTest::keyClick(s.findChild<QLineEdit *>(), Qt::Key_Return);
        QCOMPARE(s.value(), 100.0);

        QTest::mouseClick(&s, Qt::LeftButton, Qt::AltModifier, QPoint(60, 10));
        QCOMPARE(s.value(), 20.0);

        changed.clear();
        s.setValue(55);
        QCOMPARE(changed.count(), 0);
        QCOMPARE(s.valueText(), QStringLiteral("55 px"));
    }

    void numbersAsPeopleTypeThem()
    {
        auto value = [](const char *text, const QString &unit = {}) {
            bool ok = false;
            const double v = kit::parseNumber(QString::fromUtf8(text), &ok, unit);
            return ok ? v : -1e9;
        };
        QCOMPARE(value("12"), 12.0);
        QCOMPARE(value(" 12,5 "), 12.5);
        QCOMPARE(value("50 %", QStringLiteral(" %")), 50.0);
        QCOMPARE(value("16*2+4"), 36.0);
        QCOMPARE(value("4+16*2"), 36.0);
        QCOMPARE(value("(4+16)*-2"), -40.0);
        QCOMPARE(value("1920/2"), 960.0);
        for (const char *bad : { "", "abc", "1/0", "3*", "(2", "2)", "1 2", "--", "nan", "1e5x" })
            QCOMPARE(value(bad), -1e9);
        QCOMPARE(value(QByteArray(500, '(').constData()), -1e9);
    }

    void openFieldSurvivesItsControl()
    {
        int calls = 0;
        QPointer<kit::InlineEdit> field;
        {
            kit::SliderBar s(QStringLiteral("Size"), 0, 100, 20, 0);
            s.resize(200, kit::rowHeight());
            connect(&s, &kit::SliderBar::valueChanged, this, [&](double) { ++calls; });
            s.show();
            QVERIFY(QTest::qWaitForWindowExposed(&s));
            s.edit();
            field = s.findChild<kit::InlineEdit *>();
            QVERIFY(field && field->hasFocus());
            field->setText(QStringLiteral("70"));
        }
        QVERIFY(!field);
        QCOMPARE(calls, 0); // The slider was gone already

        QWidget host;
        QString got;
        auto *a = kit::InlineEdit::open(&host, QRect(0, 0, 50, 20), QStringLiteral("a"),
            [&](const QString &t) { got = t; });
        QTest::keyClick(a, Qt::Key_Escape);
        QCOMPARE(got, QString()); // Dropped
        auto *b = kit::InlineEdit::open(&host, QRect(0, 0, 50, 20), QStringLiteral("b"),
            [&](const QString &t) { got += t; });
        b->finish(true);
        b->finish(true);
        QCOMPARE(got, QStringLiteral("b")); // Once
    }

    void chipsWrapAndPick()
    {
        kit::Chips c;
        c.setItems({ { "all", "All", {} }, { "pen", "Pen", {} }, { "pencil", "Pencil", {} },
            { "water", "Watercolour", {} }, { "air", "Airbrush", {} } });
        QVERIFY(c.heightForWidth(120) > c.heightForWidth(600));
        c.resize(600, c.heightForWidth(600));
        QSignalSpy picked(&c, &kit::Chips::picked);
        QTest::mouseClick(&c, Qt::LeftButton, {}, QPoint(12, c.height() / 2));
        QCOMPARE(picked.value(0).value(0).toString(), QStringLiteral("all"));
        QCOMPARE(c.current(), QStringLiteral("all"));
        c.setCurrent(QStringLiteral("pen"));
        QCOMPARE(picked.count(), 1); // Silent
    }

    void chipsInOneLineScrollAndUnfold()
    {
        kit::Chips c;
        c.setItems({ { "all", "All", {} }, { "pen", "Pen", {} }, { "pencil", "Pencil", {} },
            { "water", "Watercolour", {} }, { "air", "Airbrush", {} }, { "last", "Nature", {} } });
        c.setFoldable(true);
        const int line = c.heightForWidth(2000);
        QCOMPARE(c.heightForWidth(160), line);
        c.resize(160, line);
        QSignalSpy picked(&c, &kit::Chips::picked), unfolded(&c, &kit::Chips::unfolded);
        QTest::mouseClick(&c, Qt::LeftButton, {}, QPoint(14, line / 2));
        QCOMPARE(picked.value(0).value(0).toString(), QStringLiteral("all"));
        // Dragging shows what comes after, and chooses nothing.
        QTest::mousePress(&c, Qt::LeftButton, {}, QPoint(100, line / 2));
        for (int x = 90; x >= -900; x -= 30)
            QTest::mouseMove(&c, QPoint(x, line / 2));
        QTest::mouseRelease(&c, Qt::LeftButton, {}, QPoint(100, line / 2));
        QCOMPARE(picked.count(), 1);
        QTest::mouseClick(&c, Qt::LeftButton, {}, QPoint(110, line / 2));
        QCOMPARE(picked.value(1).value(0).toString(), QStringLiteral("last"));
        // One that is chosen elsewhere comes into sight.
        c.setCurrent(QStringLiteral("all"));
        QTest::mouseClick(&c, Qt::LeftButton, {}, QPoint(14, line / 2));
        QCOMPARE(picked.value(2).value(0).toString(), QStringLiteral("all"));
        // The button at the end shows all lines.
        QTest::mouseClick(&c, Qt::LeftButton, {}, QPoint(160 - 14, line / 2));
        QCOMPARE(unfolded.count(), 1);
        QVERIFY(c.isUnfolded());
        QVERIFY(c.heightForWidth(160) > line);
    }

    void barSearches()
    {
        kit::PanelBar bar;
        QString text = QStringLiteral("-");
        bar.addSearch(QStringLiteral("Find"), [&](const QString &t) { text = t; });
        bar.resize(200, bar.sizeHint().height());
        bar.show();
        bar.setSearchOpen(true);
        auto *field = bar.findChild<QLineEdit *>();
        field->setText(QStringLiteral(" ink "));
        QCOMPARE(text, QStringLiteral("ink"));
        QTest::keyClick(field, Qt::Key_Escape);
        QVERIFY(!bar.isSearchOpen());
        QCOMPARE(text, QString()); // Everything is listed again
    }

    void wheelScrollsThePanelNotTheValue()
    {
        kit::SliderBar s(QStringLiteral("Size"), 0, 100, 20, 0);
        s.resize(200, 26);
        QWheelEvent plain(QPointF(20, 10), QPointF(20, 10), {}, QPoint(0, 120), Qt::NoButton,
            Qt::NoModifier, Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(&s, &plain);
        QCOMPARE(s.value(), 20.0);
        QWheelEvent ctrl(QPointF(20, 10), QPointF(20, 10), {}, QPoint(0, 120), Qt::NoButton,
            Qt::ControlModifier, Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(&s, &ctrl);
        QCOMPARE(s.value(), 21.0);
    }

    void pillsPickOne()
    {
        kit::PillRow row({ "Rect", "Ellipse", "Lasso" }, 0);
        row.resize(300, 26);
        QSignalSpy picked(&row, &kit::PillRow::picked);
        QTest::mouseClick(&row, Qt::LeftButton, {}, QPoint(280, 12));
        QCOMPARE(row.current(), 2);
        QCOMPARE(picked.takeFirst().first().toInt(), 2);
        row.setItemEnabled(1, false);
        QTest::mouseClick(&row, Qt::LeftButton, {}, QPoint(150, 12));
        QCOMPARE(row.current(), 2);
        QCOMPARE(picked.count(), 0);
        row.setCurrent(0);
        QCOMPARE(picked.count(), 0);
        QTest::keyClick(&row, Qt::Key_Right); // Passes the one that is off
        QCOMPARE(row.current(), 2);
    }

    void choicesShowPillsWhenTheyFit()
    {
        kit::Choice c(QStringLiteral("Mode"));
        c.addItems({ "Thin", "Thicken", "Even" });
        c.resize(320, 26);
        QVERIFY(c.showsPills());
        QSignalSpy changed(&c, &QComboBox::currentIndexChanged);
        QTest::mouseClick(&c, Qt::LeftButton, {}, QPoint(305, 12));
        QCOMPARE(c.currentIndex(), 2);
        QCOMPARE(changed.count(), 1);
        c.resize(110, 26);
        QVERIFY(!c.showsPills());
        c.resize(320, 26);
        c.addItems({ "D", "E", "F" });
        QVERIFY(!c.showsPills());
    }

    void formBuildsAndFolds()
    {
        const QString title = QStringLiteral("Test section");
        Preferences::instance()->settings().remove(QStringLiteral("interface/folded/") + title);
        double size = 0;
        bool on = false;
        int mode = -1;
        {
            OptionsForm f;
            f.addSection(title);
            auto *s = f.addSlider("Size", 0, 10, 5, 1, [&](double v) { size = v; }, " px");
            auto *t = f.addCheck("Snap", false, [&](bool v) { on = v; });
            auto *c = f.addCombo("Mode", { "A", "B" }, 0, [&](int i) { mode = i; });
            f.resize(260, 200);
            f.show();
            QVERIFY(QTest::qWaitForWindowExposed(&f));
            QTest::mouseClick(t, Qt::LeftButton, {}, QPoint(8, 8)); // Anywhere in the row
            QVERIFY(on);
            c->setCurrentIndex(1);
            QCOMPARE(mode, 1);
            QTest::keyClick(s, Qt::Key_Right);
            QVERIFY(size > 5);
            // One row a setting: narrow panels need no second column.
            QCOMPARE(s->width(), t->width());
            QVERIFY(f.minimumSizeHint().width() < 160);

            auto *head = f.findChild<kit::Section *>();
            QTest::mouseClick(head, Qt::LeftButton);
            QVERIFY(!s->isVisible());
        }
        OptionsForm again;
        again.addSection(title);
        auto *s = again.addSlider("Size", 0, 10, 5, 1, [](double) {});
        again.show();
        QVERIFY(!s->isVisible()); // Remembered
        Preferences::instance()->settings().remove(QStringLiteral("interface/folded/") + title);
    }

    void cardInASmallWindowIsNotCutOff()
    {
        QWidget window;
        window.resize(180, 120);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        QWidget anchor(&window);
        anchor.setGeometry(10, 10, 20, 20);
        kit::Card card(&window);
        auto *content = new QWidget;
        content->setMinimumSize(260, 240);
        card.setContent(content);
        card.openAt(&anchor);
        QVERIFY(card.isWindow());
        QVERIFY(content->width() >= 260 && content->height() >= 240);

        // With room again it is a card inside the window.
        card.dismiss();
        window.resize(600, 500);
        QTRY_COMPARE(window.width(), 600);
        card.openAt(&anchor);
        QVERIFY(!card.isWindow());
    }

    void cardClosesOutsideAndLetsThePressThrough()
    {
        QWidget window;
        window.resize(800, 600);
        QToolButton anchor(&window);
        anchor.setGeometry(4, 300, 32, 32);
        auto *under = new kit::PillRow({ "A", "B" }, 0, &window);
        under->setGeometry(500, 100, 200, 26);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));

        kit::Card card(&window);
        auto *content = new OptionsForm;
        content->addCheck("Snap", false, [](bool) { });
        card.setContent(content);
        card.openAt(&anchor, Qt::RightEdge);
        QVERIFY(card.isVisible());
        QVERIFY(card.x() > anchor.geometry().left());
        QVERIFY(window.rect().contains(card.geometry().center()));

        QTest::mouseClick(content->findChild<QCheckBox *>(), Qt::LeftButton);
        QVERIFY(card.isVisible()); // Inside: stays
        QTest::mouseClick(under, Qt::LeftButton, {}, QPoint(180, 12));
        QVERIFY(!card.isVisible());
        QCOMPARE(under->current(), 1); // The same press did its work

        card.openAt(&anchor);
        QTest::keyClick(&window, Qt::Key_Escape);
        QVERIFY(!card.isVisible());

        // The press that closes the card goes no further: whatever has the focus
        // below (a canvas with something not yet finished) does not see it.
        struct Below : QWidget {
            using QWidget::QWidget;
            int escapes = 0;
            void keyPressEvent(QKeyEvent *e) override { escapes += e->key() == Qt::Key_Escape; }
        } below(&window);
        below.show();
        card.openAt(&anchor);
        QTest::keyClick(&below, Qt::Key_Escape);
        QVERIFY(!card.isVisible());
        QCOMPARE(below.escapes, 0);
        QTest::keyClick(&below, Qt::Key_Escape);
        QCOMPARE(below.escapes, 1);

        // At the lower right corner it opens to the other side, inside the window.
        anchor.move(760, 560);
        card.openAt(&anchor, Qt::RightEdge);
        QVERIFY(card.geometry().center().x() < 760);
        QVERIFY(card.geometry().center().y() < 600);
        card.dismiss();
    }

    void thinSliderTypesAndSteps()
    {
        ThinSlider s(QStringLiteral("shell/size"), {});
        s.setRange(0.5, 500, 3.0);
        s.setDecimals(1);
        s.setValue(3);
        s.resize(s.sizeHint());
        s.show();
        QSignalSpy changed(&s, &ThinSlider::valueChanged);
        QTest::mouseClick(&s, Qt::LeftButton, {}, QPoint(s.width() - 10, 12));
        auto *edit = s.findChild<QLineEdit *>();
        QVERIFY(edit);
        edit->setText(QStringLiteral("12.5"));
        QTest::keyClick(edit, Qt::Key_Return);
        QCOMPARE(s.value(), 13.0); // Whole pixels from 10 up
        QCOMPARE(changed.count(), 1);
        s.setValue(1);
        QWheelEvent up(QPointF(60, 10), QPointF(60, 10), {}, QPoint(0, 120), Qt::NoButton,
            Qt::NoModifier, Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(&s, &up);
        QVERIFY(s.value() > 1 && s.value() < 3);
    }

    // --- Panels ------------------------------------------------------------------

    void panelsAreMadeWhenFirstSeen()
    {
        g_made = 0;
        PanelHost host(AppContext {}, new QLabel("canvas"));
        for (const char *id : { "a", "b", "c", "d" })
            host.add(info(id));
        host.applyLayout({ { "right",
            QJsonObject {
                { "groups", QJsonArray { groupOf({ "a", "b" }), groupOf({ "c" }, true) } } } } });
        host.resize(900, 600);
        host.show();
        QCOMPARE(g_made, 1); // b is behind a, c is folded, d is closed
        QVERIFY(host.isShown("a") && host.isOpen("b") && !host.isShown("b") && !host.isShown("c"));
        host.open("b");
        QCOMPARE(g_made, 2);
        QVERIFY(host.isShown("b") && !host.isShown("a"));
        host.groupOf("c")->setFolded(false);
        QCOMPARE(g_made, 3);
        QWidget *b = host.panel("b");
        host.close("b");
        host.open("b");
        QCOMPARE(host.panel("b"), b); // Closed panels keep what they hold
        QCOMPARE(g_made, 3);
    }

    void actionsFollowThePanels()
    {
        PanelHost host(AppContext {}, new QLabel("canvas"));
        for (const char *id : { "a", "b" })
            host.add(info(id));
        host.resize(900, 600);
        host.show();
        QAction *a = host.toggleAction("a");
        QVERIFY(!a->isChecked());
        a->trigger();
        QVERIFY(a->isChecked() && host.isShown("a"));
        host.open("b");
        QVERIFY(host.isShown("b"));
        host.moveToGroup("b", host.groupOf("a"));
        QVERIFY(!a->isChecked()); // Behind b now
        a->trigger(); // Comes to the front instead of closing
        QVERIFY(host.isShown("a"));
        a->trigger();
        QVERIFY(!host.isOpen("a") && !a->isChecked());
        host.setPanelsHidden(true);
        QVERIFY(!host.isShown("b") && host.isOpen("b"));
        host.setPanelsHidden(false);
        QVERIFY(host.isShown("b"));
    }

    void layoutSurvivesARoundTrip()
    {
        PanelHost host(AppContext {}, new QLabel("canvas"));
        for (const char *id : { "a", "b", "c", "d" })
            host.add(info(id));
        host.add(info("timeline", Qt::BottomDockWidgetArea));
        host.resize(1200, 800);
        host.show();
        host.open("timeline");
        host.moveTo("a", PanelHost::Area::Right);
        host.moveToGroup("b", host.groupOf("a"));
        host.moveTo("c", PanelHost::Area::Left);
        host.groupOf("c")->setFolded(true);
        host.floatPanel("d", QRect(50, 60, 300, 200));
        QVERIFY(host.isFloating("d"));
        QCoreApplication::processEvents();
        const QJsonObject saved = host.layout();

        host.applyLayout({});
        for (const QString &id : host.ids())
            QVERIFY(!host.isOpen(id));
        host.applyLayout(saved);
        QCoreApplication::processEvents();
        QCOMPARE(host.groupOf("a"), host.groupOf("b"));
        QCOMPARE(host.groupOf("a")->current(), QStringLiteral("b"));
        QCOMPARE(host.groups(PanelHost::Area::Left).size(), 1);
        QVERIFY(host.groupOf("c")->isFolded());
        QVERIFY(host.isFloating("d"));
        QCOMPARE(host.groupOf("d")->window()->size(), QSize(300, 200));

        // Damaged or foreign data does no harm.
        host.applyLayout({ { "right", QJsonArray { 1, 2 } }, { "left", "x" },
            { "bottom", QJsonObject { { "groups", QJsonArray { 5, groupOf({ "nope" }) } } } } });
        QVERIFY(host.groups(PanelHost::Area::Bottom).isEmpty());
    }

    void tabsDragBetweenGroups()
    {
        PanelHost host(AppContext {}, new QLabel("canvas"));
        for (const char *id : { "a", "b", "c" })
            host.add(info(id));
        host.applyLayout({ { "right",
            QJsonObject { { "groups", QJsonArray { groupOf({ "a", "b" }), groupOf({ "c" }) } } } } });
        host.resize(1000, 700);
        host.show();
        QVERIFY(QTest::qWaitForWindowExposed(&host));
        QCoreApplication::processEvents();

        // Onto the tabs of the other group.
        PanelGroup *second = host.groupOf("c");
        QWidget *tabs = host.groupOf("a")->header();
        const QPoint from(10, 10);
        drag(tabs, from,
            tabs->mapFromGlobal(second->header()->mapToGlobal(QPoint(second->width() / 2, 8))));
        QCOMPARE(host.groupOf("a"), second);
        QCOMPARE(second->current(), QStringLiteral("a"));
        QCOMPARE(host.groups(PanelHost::Area::Right).size(), 2);

        // The last panel takes its group with it.
        tabs = host.groupOf("b")->header();
        drag(tabs, from,
            tabs->mapFromGlobal(second->header()->mapToGlobal(QPoint(second->width() / 2, 8))));
        QCOMPARE(second->ids().size(), 3);
        QCOMPARE(host.groups(PanelHost::Area::Right).size(), 1);

        // Over the canvas: a window of its own.
        tabs = second->header();
        drag(tabs, from, tabs->mapFromGlobal(host.mapToGlobal(QPoint(300, 300))));
        QCOMPARE(second->ids().size(), 2);
    }
};

QTEST_MAIN(TstKit)
#include "tst_kit.moc"
