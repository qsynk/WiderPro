#include "app/Preferences.h"
#include "core/Document.h"
#include "panels/PanelRegistry.h"
#include "panels/colour/ColourHistoryPanel.h"
#include "panels/colour/ColourSliders.h"
#include "panels/colour/ColourWheelPanel.h"
#include "panels/colour/ShadesGrid.h"
#include "widgets/colour/ColourWheel.h"

#include <QImage>
#include <QLineEdit>
#include <QPainter>
#include <QSignalSpy>
#include <QtTest>

#include <cmath>

using namespace wp;

class TstColourWheel : public QObject {
    Q_OBJECT

private slots:
    void hsvAndHlsRoundTrip()
    {
        const QColor sample(48, 172, 214);
        double h = 0.0, s = 0.0, v = 0.0;
        ColourWheel::colorToModel(sample, ColourWheel::Model::HSV, &h, &s, &v);
        const QColor backHsv = ColourWheel::colorFromModel(ColourWheel::Model::HSV, h, s, v);
        QVERIFY(std::abs(backHsv.red() - sample.red()) <= 1);
        QVERIFY(std::abs(backHsv.green() - sample.green()) <= 1);
        QVERIFY(std::abs(backHsv.blue() - sample.blue()) <= 1);

        double lh = 0.0, ls = 0.0, ll = 0.0;
        ColourWheel::colorToModel(sample, ColourWheel::Model::HLS, &lh, &ls, &ll);
        const QColor backHls = ColourWheel::colorFromModel(ColourWheel::Model::HLS, lh, ls, ll);
        QVERIFY(std::abs(backHls.red() - sample.red()) <= 1);
        QVERIFY(std::abs(backHls.green() - sample.green()) <= 1);
        QVERIFY(std::abs(backHls.blue() - sample.blue()) <= 1);

        // Switching models on the widget preserves the RGB colour.
        ColourWheel wheel;
        wheel.setColor(sample);
        wheel.setModel(ColourWheel::Model::HLS);
        const QColor after = wheel.color();
        QVERIFY(std::abs(after.red() - sample.red()) <= 1);
        QVERIFY(std::abs(after.green() - sample.green()) <= 1);
        QVERIFY(std::abs(after.blue() - sample.blue()) <= 1);
    }

    void harmonyCalculations()
    {
        const QColor red = ColourWheel::colorFromModel(ColourWheel::Model::HSV, 0.0, 1.0, 1.0);

        const auto comp = ColourWheel::harmonyColors(
            red, ColourWheel::Harmony::Complementary, ColourWheel::Model::HSV);
        QCOMPARE(comp.size(), 2);
        QVERIFY(std::abs(comp[1].hsvHueF() * 360.0 - 180.0) < 1.5);

        const auto anal = ColourWheel::harmonyColors(
            red, ColourWheel::Harmony::Analogous, ColourWheel::Model::HSV);
        QCOMPARE(anal.size(), 3);
        QVERIFY(std::abs(anal[0].hsvHueF() * 360.0 - 330.0) < 1.5);
        QVERIFY(std::abs(anal[2].hsvHueF() * 360.0 - 30.0) < 1.5);

        const auto triad = ColourWheel::harmonyColors(
            red, ColourWheel::Harmony::Triadic, ColourWheel::Model::HSV);
        QCOMPARE(triad.size(), 3);
        QVERIFY(std::abs(triad[1].hsvHueF() * 360.0 - 120.0) < 1.5);
        QVERIFY(std::abs(triad[2].hsvHueF() * 360.0 - 240.0) < 1.5);

        const auto split = ColourWheel::harmonyColors(
            red, ColourWheel::Harmony::SplitComplementary, ColourWheel::Model::HSV);
        QCOMPARE(split.size(), 3);
        QVERIFY(std::abs(split[1].hsvHueF() * 360.0 - 150.0) < 1.5);
        QVERIFY(std::abs(split[2].hsvHueF() * 360.0 - 210.0) < 1.5);

        const auto tet = ColourWheel::harmonyColors(
            red, ColourWheel::Harmony::Tetradic, ColourWheel::Model::HSV);
        QCOMPARE(tet.size(), 4);
        QVERIFY(std::abs(tet[1].hsvHueF() * 360.0 - 90.0) < 1.5);
        QVERIFY(std::abs(tet[2].hsvHueF() * 360.0 - 180.0) < 1.5);
        QVERIFY(std::abs(tet[3].hsvHueF() * 360.0 - 270.0) < 1.5);

        const auto mono = ColourWheel::harmonyColors(
            ColourWheel::colorFromModel(ColourWheel::Model::HLS, 210.0, 0.8, 0.5),
            ColourWheel::Harmony::Monochromatic, ColourWheel::Model::HLS);
        QCOMPARE(mono.size(), 3);
        QVERIFY(mono[0].lightnessF() < mono[1].lightnessF());
        QVERIFY(mono[2].lightnessF() > mono[1].lightnessF());
    }

    void gamutMaskContainmentAndClamping()
    {
        ColourWheel wheel;
        wheel.setModel(ColourWheel::Model::HSV);
        wheel.setGamutMask(ColourWheel::GamutMask::DominantHue);
        wheel.setGamutRotation(0.0); // Allows hues near 0 deg (red), excludes saturated green/cyan.

        const QColor pureRed = ColourWheel::colorFromModel(ColourWheel::Model::HSV, 0.0, 0.85, 0.9);
        const QColor pureCyan
            = ColourWheel::colorFromModel(ColourWheel::Model::HSV, 180.0, 0.95, 0.9);
        QVERIFY(wheel.isInGamut(pureRed));
        QVERIFY(!wheel.isInGamut(pureCyan));

        const QColor clamped = wheel.clampToGamut(pureCyan);
        QVERIFY(wheel.isInGamut(clamped));
        QVERIFY(clamped.hsvSaturationF() < pureCyan.hsvSaturationF());

        // Rotating the gamut mask by 180 deg flips cyan into gamut and red out.
        wheel.setGamutRotation(180.0);
        QVERIFY(wheel.isInGamut(pureCyan));
        QVERIFY(!wheel.isInGamut(pureRed));
    }

    void wheelInteractionAndPainting()
    {
        ColourWheel wheel;
        wheel.resize(240, 240);
        wheel.setHarmony(ColourWheel::Harmony::Triadic);
        wheel.setGamutMask(ColourWheel::GamutMask::AtmosphericTriad);
        wheel.setConstrainToGamut(true);

        // Paint both Square and Triangle in HSV and HLS to verify no crashes/NaNs.
        for (auto model : { ColourWheel::Model::HSV, ColourWheel::Model::HLS }) {
            wheel.setModel(model);
            for (auto shape : { ColourWheel::InnerShape::Square, ColourWheel::InnerShape::Triangle }) {
                wheel.setInnerShape(shape);
                QImage img(240, 240, QImage::Format_ARGB32);
                wheel.render(&img);
                QVERIFY(!img.isNull());
            }
        }

        // Click on the hue ring (right side -> ~90 deg hue) and verify colorChanged fires.
        wheel.setConstrainToGamut(false);
        wheel.setGamutMask(ColourWheel::GamutMask::None);
        wheel.setComponents(0.0, 0.8, 0.9);
        QSignalSpy spy(&wheel, &ColourWheel::colorChanged);
        QTest::mousePress(&wheel, Qt::LeftButton, Qt::NoModifier, QPoint(225, 120));
        QTest::mouseRelease(&wheel, Qt::LeftButton, Qt::NoModifier, QPoint(225, 120));
        QVERIFY(spy.count() >= 1);
        QVERIFY(std::abs(wheel.hue() - 90.0) < 12.0);
    }

    void wheelPanelUndoableEditAndAddHarmony()
    {
        Document doc;
        doc.resetScene(Scene::createDefault());
        QVERIFY(!doc.scene().palettes.isEmpty());
        const ColorId firstId = doc.scene().palettes.palettes.first().swatches.first().id;
        doc.setCurrentColor(firstId);

        AppContext ctx;
        ctx.doc = &doc;
        ColourWheelPanel panel(ctx);

        const QColor orig = doc.scene().palettes.colorOf(firstId);
        const QColor edited(12, 180, 95);

        // Choosing a colour is only that: the palette and the art stay.
        panel.setEditsPalette(false);
        panel.applyColor(edited, false);
        QCOMPARE(doc.currentColor(), freeColor(edited));
        QCOMPARE(doc.scene().palettes.colorOf(firstId), orig);
        QCOMPARE(doc.undoStack()->count(), 0);

        // Unless the panel is told to change the palette.
        doc.setCurrentColor(firstId);
        panel.setEditsPalette(true);
        panel.applyColor(edited, false);
        QCOMPARE(doc.scene().palettes.colorOf(firstId), edited);
        QCOMPARE(doc.undoStack()->count(), 1);

        // Second drag call merges into the same undo step.
        const QColor edited2(15, 200, 110);
        panel.applyColor(edited2, false);
        QCOMPARE(doc.scene().palettes.colorOf(firstId), edited2);
        QCOMPARE(doc.undoStack()->count(), 1);

        doc.undoStack()->undo();
        QCOMPARE(doc.scene().palettes.colorOf(firstId), orig);

        // Adding triadic harmony swatches creates 3 swatches in one undo macro.
        panel.wheel()->setColor(QColor(220, 40, 40));
        panel.wheel()->setHarmony(ColourWheel::Harmony::Triadic);
        const int beforeSwatches = doc.scene().palettes.palettes.first().swatches.size();
        const int added = panel.addHarmonySwatches();
        QCOMPARE(added, 3);
        QCOMPARE(doc.scene().palettes.palettes.first().swatches.size(), beforeSwatches + 3);
        doc.undoStack()->undo();
        QCOMPARE(doc.scene().palettes.palettes.first().swatches.size(), beforeSwatches);
        panel.setEditsPalette(false);
    }

    void shadesStayWhilePickingFromThem()
    {
        const QColor red(200, 40, 40);
        QVERIFY(ShadesGrid::variant(red, 0, 4).lightness() > red.lightness());
        QVERIFY(ShadesGrid::variant(red, 1, 4).value() < red.value());
        QVERIFY(ShadesGrid::variant(red, 2, 6).hsvSaturation() == 0);
        QCOMPARE(ShadesGrid::variant(red, 3, 3).rgb(), red.rgb());

        ShadesGrid grid;
        grid.resize(220, grid.sizeHint().height());
        grid.follow(red);
        QSignalSpy spy(&grid, &ShadesGrid::picked);
        QTest::mouseClick(&grid, Qt::LeftButton, {}, grid.cellRect(1, 3).center());
        QCOMPARE(spy.count(), 1);
        const QColor darker = spy.first().first().value<QColor>();
        grid.follow(darker);
        QCOMPARE(grid.base().rgb(), red.rgb()); // Picking from the grid keeps it
        grid.follow(QColor(0, 90, 200));
        QCOMPARE(grid.base().rgb(), QColor(0, 90, 200).rgb());
    }

    void slidersKnowTheirModels()
    {
        using Model = ColourSliders::Model;
        const QColor samples[] = { Qt::black, Qt::white, QColor(255, 0, 0), QColor(0, 255, 255),
            QColor(12, 34, 56), QColor(200, 180, 20), QColor(128, 128, 128), QColor(0, 0, 255) };
        for (Model m : { Model::Rgb, Model::Hsv, Model::Hsl, Model::Cmyk, Model::Oklch })
            for (const QColor &c : samples) {
                const QColor back = ColourSliders::fromChannels(m, ColourSliders::toChannels(m, c));
                const int off = std::max({ std::abs(back.red() - c.red()),
                    std::abs(back.green() - c.green()), std::abs(back.blue() - c.blue()) });
                QVERIFY2(off <= 2, qPrintable(QStringLiteral("model %1: %2 became %3")
                                                  .arg(int(m)).arg(c.name(), back.name())));
            }
        // Every position of every slider is a colour the screen can show.
        for (double chroma : { 0.0, 50.0, 100.0 })
            for (double hue = 0; hue <= 360; hue += 30)
                QVERIFY(ColourSliders::fromChannels(Model::Oklch, { 60, chroma, hue, 0 }).isValid());
        QCOMPARE(ColourSliders::fromChannels(Model::Grey, { 100, 0, 0, 0 }), QColor(Qt::black));

        // Grey has no hue. The slider keeps the one it had.
        ColourSliders s;
        s.setModel(Model::Hsv);
        s.setColour(QColor::fromHsv(210, 200, 200));
        s.setColour(QColor(90, 90, 90));
        auto *hue = s.findChild<ChannelSlider *>();
        QVERIFY(std::abs(hue->value() - 210) < 2);
    }

    void typedAndRecentColours()
    {
        Document doc;
        AppContext ctx;
        ctx.doc = &doc;
        auto *prefs = Preferences::instance();
        const QVariant before = prefs->value(QStringLiteral("colour/history"));
        prefs->setValue(QStringLiteral("colour/history"), QStringList());
        ColourWheelPanel panel(ctx);
        auto *hex = panel.findChild<QLineEdit *>(QStringLiteral("colourHex"));
        QVERIFY(hex);
        hex->setText(QStringLiteral("ff8800")); // The # may be left out
        QTest::keyClick(hex, Qt::Key_Return);
        QCOMPARE(doc.scene().palettes.colorOf(doc.currentColor()), QColor(0xff, 0x88, 0));
        QTRY_COMPARE(prefs->value(QStringLiteral("colour/history")).toStringList().value(0),
            QStringLiteral("#ffff8800"));
        hex->setText(QStringLiteral("nothing"));
        QTest::keyClick(hex, Qt::Key_Return);
        QCOMPARE(hex->text(), QStringLiteral("#FF8800"));
        prefs->setValue(QStringLiteral("colour/history"), before);
    }

    void colourHistoryRecordDedupPickAndPersistence()
    {
        Document doc;
        doc.resetScene(Scene::createDefault());
        Palette &pal = doc.scene().palettes.palettes.first();
        const ColorId cRed = pal.addSolid(QStringLiteral("Red"), QColor(230, 30, 30));
        const ColorId cBlue = pal.addSolid(QStringLiteral("Blue"), QColor(30, 60, 230));

        AppContext ctx;
        ctx.doc = &doc;
        ColourHistoryPanel history(ctx);
        history.setPersistenceEnabled(false);
        history.clearHistory();

        doc.setCurrentColor(cRed);
        doc.setCurrentColor(cBlue);
        QCOMPARE(history.colors().size(), 2);
        QCOMPARE(history.colors()[0], QColor(30, 60, 230));
        QCOMPARE(history.colors()[1], QColor(230, 30, 30));

        // Picking cRed again moves it to the front instead of duplicating it.
        doc.setCurrentColor(cRed);
        QCOMPARE(history.colors().size(), 2);
        QCOMPARE(history.colors()[0], QColor(230, 30, 30));

        // A colour no swatch has is used as it is. A swatch is made on request.
        const QColor mint(40, 220, 170);
        const int beforeCount = doc.scene().palettes.palettes.first().swatches.size();
        QCOMPARE(history.pickColor(mint), freeColor(mint));
        QCOMPARE(doc.scene().palettes.palettes.first().swatches.size(), beforeCount);
        const ColorId pickedId = history.pickColor(mint, true);
        QVERIFY(pickedId != 0);
        QCOMPARE(doc.currentColor(), pickedId);
        QCOMPARE(doc.scene().palettes.palettes.first().swatches.size(), beforeCount + 1);
        QCOMPARE(history.colors().first(), mint);

        // Picking an already-existing colour selects the existing swatch without adding a copy.
        const ColorId existingId = history.pickColor(QColor(30, 60, 230));
        QCOMPARE(existingId, cBlue);
        QCOMPARE(doc.scene().palettes.palettes.first().swatches.size(), beforeCount + 1);

        // Max entries cap works cleanly.
        history.setMaxEntries(2);
        QCOMPARE(history.colors().size(), 2);

        // Persistence round-trip via Preferences.
        const QVariant prevPref = Preferences::instance()->value(QStringLiteral("colour/history"));
        history.setPersistenceEnabled(true);
        history.saveToPreferences();
        ColourHistoryPanel restored(ctx);
        QCOMPARE(restored.colors().size(), 2);
        QCOMPARE(restored.colors()[0], history.colors()[0]);
        Preferences::instance()->setValue(QStringLiteral("colour/history"), prevPref);
    }

    void panelsRegistered()
    {
        bool foundWheel = false;
        bool foundHistory = false;
        for (const PanelInfo &p : PanelRegistry::panels()) {
            if (p.id == QLatin1String("colourwheel")) {
                foundWheel = true;
                QCOMPARE(p.area, Qt::RightDockWidgetArea);
                QCOMPARE(p.tabGroup, QStringLiteral("right-bottom"));
                QVERIFY(bool(p.create));
            }
            if (p.id == QLatin1String("colourhistory")) {
                foundHistory = true;
                QCOMPARE(p.area, Qt::RightDockWidgetArea);
                QCOMPARE(p.tabGroup, QStringLiteral("right-bottom"));
                QVERIFY(bool(p.create));
            }
        }
        QVERIFY(foundWheel);
        QVERIFY(foundHistory);
    }
};

QTEST_MAIN(TstColourWheel)
#include "tst_colour_wheel.moc"
