// How long each effect of the library takes on a 1080p picture with art on it.
// Run with -v2 or read the qInfo lines; the slowest ten are in
// docs/PERF-PLAN.md.

#include "PerfSupport.h"

#include "core/EffectCatalog.h"
#include "render/Renderer.h"

#include <QElapsedTimer>
#include <QPainter>
#include <QTest>

#include <algorithm>
#include <ctime>

using namespace wp;

// A 1080p picture full of art.
static QImage busyArt()
{
    QImage art(1920, 1080, QImage::Format_ARGB32_Premultiplied);
    art.fill(Qt::transparent);
    QPainter p(&art);
    p.setRenderHint(QPainter::Antialiasing);
    for (int i = 0; i < 40; ++i) {
        p.setPen(QPen(Qt::black, 4));
        p.setBrush(QColor(6 * i, 255 - 5 * i, 100 + 3 * i));
        p.drawEllipse(QPointF(90 + (i * 373) % 1740, 90 + (i * 211) % 900), 80 + i, 60 + i % 30);
    }
    return art;
}

class TestEffectSpeed : public QObject {
    Q_OBJECT

private slots:
    // The slowest ones, in processor time too: other programs share the cores.
    void slowOnes_data()
    {
        QTest::addColumn<int>("type");
        for (const char *id : { "spinBlur", "radialBlur", "painting", "pencil", "roughEdges" })
            QTest::addRow("%s", id) << int(effectInfo(QString::fromLatin1(id))->type);
    }
    void slowOnes()
    {
        QFETCH(int, type);
        const QImage art = busyArt();
        const LayerEffect effect = LayerEffect::create(LayerEffect::Type(type));
        QImage out;
        double wall = 1e9, cpu = 1e9;
        for (int i = 0; i < 5; ++i) {
            QImage img = art.copy();
            const std::clock_t before = std::clock();
            QElapsedTimer t;
            t.start();
            Renderer::applyEffect(img, effect, 1.0);
            wall = std::min(wall, t.nsecsElapsed() / 1e6);
            cpu = std::min(cpu, (std::clock() - before) * 1000.0 / CLOCKS_PER_SEC);
            out = img;
        }
        qInfo("%.0f ms, %.0f ms of processor time", wall, cpu);
        if (const QString to = qEnvironmentVariable("WP_EFFECT_DUMP"); !to.isEmpty())
            out.save(to + u'/' + QString::fromLatin1(QTest::currentDataTag()) + QStringLiteral(".png"));
        // The aim is 60 ms on four free cores; this only catches a return to the old ways.
        QVERIFY2(cpu < wptest::perfLimitMs(800), "an effect has become slow");
    }

    void everyEffectAt1080p()
    {
        const QImage art = busyArt();
        QVector<std::pair<double, QString>> times;
        for (const EffectInfo &info : effectCatalog()) {
            const LayerEffect effect = LayerEffect::create(info.type);
            if (info.type == LayerEffect::Type::MatteTone || info.type == LayerEffect::Type::ColourOverride)
                continue;
            const qint64 ns = wptest::bestNs(2, [&] {
                QImage img = art.copy();
                Renderer::applyEffect(img, effect, 1.0);
            });
            times.push_back({ ns / 1e6, info.id });
        }
        std::sort(times.rbegin(), times.rend());
        QString slowest;
        for (int i = 0; i < 10; ++i)
            slowest += QStringLiteral("%1 %2, ").arg(times[i].second).arg(times[i].first, 0, 'f', 0);
        qInfo("slowest (ms): %s", qPrintable(slowest));
        // A guard against one becoming far slower. The effects use every core,
        // which other tests may be using at the same time, so there is room.
        QVERIFY2(times.first().first < wptest::perfLimitMs(3000), qPrintable(times.first().second));
    }

    // What lies clear of the art costs little in a zoom or spin blur and comes
    // out clear: faint specks far away change nothing else.
    void centreBlursSkipOnlyWhatIsClear_data()
    {
        QTest::addColumn<int>("type");
        QTest::addColumn<double>("strength");
        for (double strength : { 5.0, 40.0, 100.0 }) {
            QTest::addRow("zoom %g", strength) << int(LayerEffect::Type::RadialBlur) << strength;
            QTest::addRow("spin %g", strength * 1.8) << int(LayerEffect::Type::SpinBlur) << strength * 1.8;
        }
    }
    void centreBlursSkipOnlyWhatIsClear()
    {
        QFETCH(int, type);
        QFETCH(double, strength);
        LayerEffect effect = LayerEffect::create(LayerEffect::Type(type));
        effect.params[type == int(LayerEffect::Type::SpinBlur) ? "angle" : "amount"] = strength;
        effect.params["centerX"] = 60;
        effect.params["centerY"] = -20;
        QImage art(480, 270, QImage::Format_ARGB32_Premultiplied);
        art.fill(Qt::transparent);
        {
            QPainter p(&art);
            p.setRenderHint(QPainter::Antialiasing);
            p.setBrush(QColor(200, 40, 90, 210));
            p.drawEllipse(QRectF(300, 60, 90, 70));
        }
        QImage clipped = art.copy();
        Renderer::applyEffect(clipped, effect, 1.0);
        // Faint specks in two corners: now nothing is clear of the art.
        QImage everywhere = art.copy();
        everywhere.setPixel(0, 0, 0x01000000);
        everywhere.setPixel(479, 269, 0x01000000);
        Renderer::applyEffect(everywhere, effect, 1.0);
        int different = 0;
        for (int y = 0; y < 270; ++y)
            for (int x = 0; x < 480; ++x) {
                const QRgb a = clipped.pixel(x, y), b = everywhere.pixel(x, y);
                if (std::abs(qAlpha(a) - qAlpha(b)) > 1 || std::abs(qRed(a) - qRed(b)) > 1)
                    ++different;
            }
        QCOMPARE(different, 0);
    }

    void aSmallDrawingBlursQuickly()
    {
        QImage art(1920, 1080, QImage::Format_ARGB32_Premultiplied);
        art.fill(Qt::transparent);
        {
            QPainter p(&art);
            p.setBrush(Qt::black);
            p.drawEllipse(QRectF(1200, 300, 300, 300));
        }
        for (const auto type : { LayerEffect::Type::RadialBlur, LayerEffect::Type::SpinBlur }) {
            const qint64 ns = wptest::bestNs(2, [&] {
                QImage img = art.copy();
                Renderer::applyEffect(img, LayerEffect::create(type), 1.0);
            });
            qInfo("%s on a small drawing: %.0f ms", qPrintable(LayerEffect::typeName(type)), ns / 1e6);
            QVERIFY(ns / 1e6 < wptest::perfLimitMs(250));
        }
    }
};

QTEST_MAIN(TestEffectSpeed)
#include "tst_effect_speed.moc"
