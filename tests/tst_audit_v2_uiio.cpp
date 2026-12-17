// Regression tests for the v2 audit findings in file parsers, brush UI and panels (P0.2, P0.7,
// P1.18-P1.22 and related P2/P3 items).
#include "app/PlaybackController.h"
#include "core/BrushLibrary.h"
#include "core/Document.h"
#include "io/ProjectIO.h"
#include "io/psd/PsdFile.h"
#include "panels/layers/SubLayersWidget.h"
#include "render/Effects.h"
#include "render/Renderer.h"
#include "widgets/KeyUtil.h"

#include <QBuffer>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLineEdit>
#include <QPainter>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>

#include <cmath>
#include <limits>

using namespace wp;

namespace {

quint32 crc32of(const QByteArray &d)
{
    quint32 c = 0xffffffffu;
    for (uchar b : d) {
        c ^= b;
        for (int k = 0; k < 8; ++k)
            c = (c >> 1) ^ (0xedb88320u & (~(c & 1) + 1));
    }
    return ~c;
}

// A PNG whose header claims w x h pixels (the data is not valid for that size).
QByteArray pngClaiming(quint32 w, quint32 h)
{
    auto be32 = [](QByteArray &b, quint32 v) {
        for (int s = 24; s >= 0; s -= 8)
            b.append(char(v >> s));
    };
    QByteArray out("\x89PNG\r\n\x1a\n", 8);
    QByteArray ihdr;
    be32(ihdr, w);
    be32(ihdr, h);
    ihdr.append(char(8)).append(char(6)).append(char(0)).append(char(0)).append(char(0));
    QByteArray typed = QByteArray("IHDR") + ihdr;
    be32(out, quint32(ihdr.size()));
    out += typed;
    be32(out, crc32of(typed));
    QByteArray idat = QByteArray("IDAT") + QByteArray(8, '\0');
    be32(out, 8);
    out += idat;
    be32(out, crc32of(idat));
    QByteArray iend("IEND");
    be32(out, 0);
    out += iend;
    be32(out, crc32of(iend));
    return out;
}

QJsonObject drawingWithBitmap(const QJsonValue &scale, const QString &png)
{
    QJsonObject bitmap { { "png", png }, { "origin", QJsonArray { 0, 0 } } };
    if (!scale.isUndefined())
        bitmap["scale"] = scale;
    QJsonObject art { { "bitmap", bitmap } };
    return { { "name", "d" }, { "art", QJsonArray { art } } };
}

QString smallPngBase64()
{
    QImage img(4, 4, QImage::Format_ARGB32);
    img.fill(Qt::red);
    QByteArray bytes;
    QBuffer buf(&bytes);
    buf.open(QIODevice::WriteOnly);
    img.save(&buf, "PNG");
    return QString::fromLatin1(bytes.toBase64());
}

} // namespace

class TestAuditV2UiIo : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { QStandardPaths::setTestModeEnabled(true); }

    // ---- P0.7 -----------------------------------------------------------------------
    void psdInvertedLayerRectIsEmptyNotOverflow()
    {
        io::psd::PsdDocument doc;
        doc.width = 8;
        doc.height = 8;
        io::psd::PsdLayer l;
        l.name = QStringLiteral("empty");
        doc.layers.push_back(l);
        QString err;
        QByteArray bytes = io::psd::writePsd(doc, &err);
        QVERIFY2(!bytes.isEmpty(), qPrintable(err));
        io::psd::PsdDocument ok;
        QVERIFY2(io::psd::readPsd(bytes, &ok, &err), qPrintable(err));

        // Patch bottom and right to a huge negative value: both extents negative.
        const QByteArray pattern = QByteArray("\x00\x01", 2) + QByteArray(16, '\0');
        const int at = bytes.indexOf(pattern);
        QVERIFY(at > 0);
        const int rect = at + 2;
        const quint32 neg = 0xA0000000u; // -1610612736: (neg * neg * 8) as int64 stays positive
        for (int i = 0; i < 4; ++i) {
            bytes[rect + 8 + i] = char(neg >> (24 - 8 * i));
            bytes[rect + 12 + i] = char(neg >> (24 - 8 * i));
        }
        io::psd::PsdDocument back;
        QVERIFY2(io::psd::readPsd(bytes, &back, &err), qPrintable(err)); // An empty layer
        QCOMPARE(back.layers.size(), 1);
        QVERIFY(back.layers[0].image.isNull());
    }

    void bitmapScaleIsValidated()
    {
        for (const QJsonValue &sc : { QJsonValue(0.0), QJsonValue(-2.0), QJsonValue(1e-300),
                 QJsonValue(std::numeric_limits<double>::infinity()), QJsonValue(1e300) }) {
            const Drawing d = io::drawingFromJson(drawingWithBitmap(sc, smallPngBase64()));
            const double s = d.art[0].bitmap.scale;
            QVERIFY2(std::isfinite(s) && s > 0.0 && s >= 1.0 / 1024.0 && s <= 1024.0,
                qPrintable(QString::number(s)));
        }
        const Drawing ok = io::drawingFromJson(drawingWithBitmap(0.5, smallPngBase64()));
        QCOMPARE(ok.art[0].bitmap.scale, 0.5);
        QCOMPARE(ok.art[0].bitmap.image.size(), QSize(4, 4));
    }

    void base64ImageDimensionsAreCapped()
    {
        const QString huge = QString::fromLatin1(pngClaiming(60000, 60000).toBase64());
        const Drawing d = io::drawingFromJson(drawingWithBitmap(1.0, huge));
        QVERIFY(d.art[0].bitmap.image.isNull());
        const QString wide = QString::fromLatin1(pngClaiming(2000000000u, 1).toBase64());
        QVERIFY(io::drawingFromJson(drawingWithBitmap(1.0, wide)).art[0].bitmap.image.isNull());
    }

    void layerFromJsonDepthIsCapped()
    {
        QJsonObject o = io::layerToJson(Layer(LayerType::Group, QStringLiteral("leaf")));
        for (int i = 0; i < 300; ++i) {
            QJsonObject parent = io::layerToJson(Layer(LayerType::Group, QStringLiteral("g")));
            parent["children"] = QJsonArray { o };
            o = parent;
        }
        auto l = io::layerFromJson(o);
        QVERIFY(l);
        int depth = 0;
        for (const Layer *c = l.get(); c && !c->children.empty(); c = c->children.front().get())
            ++depth;
        QVERIFY2(depth <= 70 && depth >= 10, qPrintable(QString::number(depth)));
    }

    void hostileEffectParametersDoNotBreakRendering()
    {
        Document doc;
        Layer *l = doc.addLayer(LayerType::Drawing, QStringLiteral("L"));
        QVERIFY(l);
        const double nan = std::numeric_limits<double>::quiet_NaN();
        for (double bad : { 1e300, -1e300, nan }) {
            l->effects.clear();
            for (auto t : { LayerEffect::Type::Blur, LayerEffect::Type::Glow,
                     LayerEffect::Type::DropShadow, LayerEffect::Type::ColorAdjust,
                     LayerEffect::Type::PaperTexture, LayerEffect::Type::Posterize,
                     LayerEffect::Type::Levels, LayerEffect::Type::RadialBlur }) {
                LayerEffect e = LayerEffect::create(t);
                for (auto it = e.params.begin(); it != e.params.end(); ++it)
                    if (it.value().metaType().id() == QMetaType::Double)
                        it.value() = bad;
                l->effects.push_back(e);
            }
            const QImage img = Renderer::renderFrame(doc.scene(), 0, 0.1);
            QVERIFY(!img.isNull());
        }
    }

    void paperTextureKeepsLargeStoredSeeds()
    {
        // Seeds above 2^30 are valid stored values (they used to reach the hash unclamped).
        auto render = [](double seed) {
            QImage img(64, 64, QImage::Format_ARGB32_Premultiplied);
            img.fill(QColor(200, 200, 200));
            LayerEffect e = LayerEffect::create(LayerEffect::Type::PaperTexture);
            e.params[QStringLiteral("seed")] = seed;
            e.params[QStringLiteral("amount")] = 1.0;
            applyExtendedEffect(img, e, 1.0, 0);
            return img;
        };
        // Differs from the 2^30 clamp value only if the seed is kept as stored.
        QVERIFY(render(2.0e9) != render(double(1 << 30)));
        render(std::numeric_limits<double>::quiet_NaN()); // Must not trap
        render(-5.0);
    }

    // ---- P1.20-P1.22 / P2 brush --------------------------------------------------------
    void brushFileNamesNeverCollideOrUseDeviceNames()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        auto *lib = BrushLibrary::instance();
        lib->setUserFolder(dir.path());
        BrushPreset a = BrushPreset::defaultPen();
        a.id = QStringLiteral("a b");
        BrushPreset b = BrushPreset::defaultPen();
        b.id = QStringLiteral("a_b");
        BrushPreset c = BrushPreset::defaultPen();
        c.id = QStringLiteral("NUL");
        c.name = QStringLiteral("nul brush");
        a.name = QStringLiteral("space");
        b.name = QStringLiteral("underscore");
        QCOMPARE(lib->addPreset(a), a.id);
        QCOMPARE(lib->addPreset(b), b.id);
        QCOMPARE(lib->addPreset(c), c.id);
        const QStringList files = QDir(dir.path()).entryList({ "*.wpbrush" }, QDir::Files);
        QCOMPARE(files.size(), 3);
        for (const QString &f : files)
            QVERIFY2(!f.startsWith(QLatin1String("NUL."), Qt::CaseInsensitive), qPrintable(f));
        // Both survive a reload with their own settings.
        lib->setUserFolder(dir.path());
        QCOMPARE(lib->preset(QStringLiteral("a b"))->name, QStringLiteral("space"));
        QCOMPARE(lib->preset(QStringLiteral("a_b"))->name, QStringLiteral("underscore"));
        QVERIFY(lib->preset(QStringLiteral("NUL")));
        lib->setUserFolder(QString());
    }

    void legacyBrushFileNamesStillResetAndDelete()
    {
        // Files written before ids with unsafe characters got a hash suffix: "a b" -> a_b.wpbrush.
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        auto *lib = BrushLibrary::instance();
        lib->setUserFolder(dir.path());
        auto writeLegacy = [&](const QString &fileName, const QString &id, const QString &name) {
            BrushPreset p = BrushPreset::defaultPen();
            p.id = id;
            p.name = name;
            QFile f(dir.filePath(fileName));
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(QJsonDocument(p.toJson()).toJson(QJsonDocument::Compact));
        };
        writeLegacy(QStringLiteral("a_b.wpbrush"), QStringLiteral("a b"), QStringLiteral("old"));
        // A different preset whose plain id owns the legacy name of "a b" must be left alone.
        writeLegacy(QStringLiteral("x_y.wpbrush"), QStringLiteral("x_y"), QStringLiteral("plain"));
        lib->setUserFolder(dir.path());
        QVERIFY(lib->preset(QStringLiteral("a b")));
        QVERIFY(lib->removePreset(QStringLiteral("a b")));
        lib->setUserFolder(dir.path());
        QVERIFY(!lib->preset(QStringLiteral("a b")));
        QVERIFY(lib->preset(QStringLiteral("x_y")));
        // A legacy file named after another id is not deleted by removing "x y".
        BrushPreset other = BrushPreset::defaultPen();
        other.id = QStringLiteral("x y");
        lib->addPreset(other);
        QVERIFY(lib->removePreset(QStringLiteral("x y")));
        lib->setUserFolder(dir.path());
        QVERIFY(lib->preset(QStringLiteral("x_y")));
        lib->setUserFolder(QString());
    }

    void brushSaveFailureIsReported()
    {
        QTemporaryDir dir;
        auto *lib = BrushLibrary::instance();
        // A file where the folder should be: the preset file cannot be written.
        QFile blocker(dir.filePath(QStringLiteral("brushes")));
        QVERIFY(blocker.open(QIODevice::WriteOnly));
        blocker.close();
        lib->setUserFolder(dir.filePath(QStringLiteral("brushes")));
        BrushPreset p = BrushPreset::defaultPen();
        p.id = QStringLiteral("unsavable");
        lib->addPreset(p);
        QVERIFY(!lib->lastSaveError().isEmpty());
        QVERIFY(lib->preset(QStringLiteral("unsavable"))); // Kept in memory
        lib->removePreset(QStringLiteral("unsavable"));
        lib->setUserFolder(dir.filePath(QStringLiteral("ok")));
        lib->addPreset(p);
        QVERIFY(lib->lastSaveError().isEmpty());
        lib->removePreset(QStringLiteral("unsavable"));
    }

    void abrImportEmitsPresetsChangedOnce()
    {
        // 3 sampled tips in a v2 file
        QByteArray f;
        auto u16 = [&](int v) { f.append(char(v >> 8)).append(char(v)); };
        auto u32 = [&](quint32 v) {
            for (int s = 24; s >= 0; s -= 8)
                f.append(char(v >> s));
        };
        u16(2);
        u16(3);
        for (int n = 0; n < 3; ++n) {
            QByteArray body;
            auto b16 = [&](int v) { body.append(char(v >> 8)).append(char(v)); };
            auto b32 = [&](quint32 v) {
                for (int s = 24; s >= 0; s -= 8)
                    body.append(char(v >> s));
            };
            b32(0);
            b16(25);
            b32(2); // Name: 2 UTF-16 chars
            b16('A');
            b16(0);
            body.append(char(1));
            for (int k = 0; k < 4; ++k)
                b16(0);
            b32(0);
            b32(0);
            b32(4);
            b32(4);
            b16(8);
            body.append(char(0));
            body.append(QByteArray(16, char(128)));
            u16(2);
            u32(quint32(body.size()));
            f.append(body);
        }
        QTemporaryDir dir;
        QFile out(dir.filePath(QStringLiteral("set.abr")));
        QVERIFY(out.open(QIODevice::WriteOnly));
        out.write(f);
        out.close();
        auto *lib = BrushLibrary::instance();
        lib->setUserFolder(dir.filePath(QStringLiteral("user")));
        QSignalSpy spy(lib, &BrushLibrary::presetsChanged);
        QString err;
        const QStringList ids = lib->importFile(out.fileName(), &err);
        QVERIFY2(ids.size() == 3, qPrintable(err));
        QCOMPARE(spy.size(), 1);
        for (const QString &id : ids)
            lib->removePreset(id);
    }

    void alphaImageTipKeepsFullAlpha()
    {
        QTemporaryDir dir;
        auto *lib = BrushLibrary::instance();
        lib->setUserFolder(dir.filePath(QStringLiteral("user")));
        QImage img(8, 8, QImage::Format_ARGB32);
        img.fill(Qt::transparent);
        img.setPixelColor(3, 3, Qt::white); // Opaque white pixel on transparent
        const QString png = dir.filePath(QStringLiteral("tip.png"));
        QVERIFY(img.save(png));
        const QStringList ids = lib->importFile(png);
        QCOMPARE(ids.size(), 1);
        const QImage tip = lib->preset(ids.first())->tip.image;
        QCOMPARE(int(tip.constScanLine(3)[3]), 255); // Not capped at 128
        QCOMPARE(int(tip.constScanLine(0)[0]), 0);
        lib->removePreset(ids.first());
    }

    // ---- P3 -------------------------------------------------------------------------------
    void plainKeyToleratesNull() { QVERIFY(!isPlainKey(nullptr)); }

    // ---- P2 playback ----------------------------------------------------------------------
    void playbackDoesNotJumpWhenFpsChanges()
    {
        Document doc;
        doc.setSceneSettings(doc.scene().width, doc.scene().height, 24, 500,
            doc.scene().backgroundColor);
        PlaybackController pc(&doc);
        pc.play();
        QTest::qWait(300);
        const int before = doc.currentFrame();
        QVERIFY(before > 0 && before < 30);
        doc.setSceneSettings(doc.scene().width, doc.scene().height, 100, 500,
            doc.scene().backgroundColor);
        QTest::qWait(30);
        const int after = doc.currentFrame();
        // Without a re-base the playhead would jump to elapsed * 100 fps (>= 30 frames at once).
        QVERIFY2(after - before < 15, qPrintable(QStringLiteral("%1 -> %2").arg(before).arg(after)));
        pc.stop();
    }

    // ---- P2 sub-layer rename ----------------------------------------------------------------
    void subLayerRenameEscapeCancels()
    {
        Document doc;
        Layer *l = doc.addLayer(LayerType::Drawing, QStringLiteral("L"));
        QVERIFY(l);
        doc.setCurrentLayer(l->uid);
        const Uid sub = doc.addSubLayer(l->uid, QStringLiteral("Rough"),
            SubLayerDef::Role::Normal, ArtLayer::Colour, ArtMode::Bitmap);
        QVERIFY(sub);
        SubLayersList list(&doc);
        list.resize(240, 200);
        list.show();
        QVERIFY(QTest::qWaitForWindowExposed(&list));
        list.renameSubLayer(sub);
        auto *editor = list.findChild<QLineEdit *>();
        QVERIFY(editor && editor->isVisible());
        editor->setText(QStringLiteral("Changed"));
        QTest::keyClick(editor, Qt::Key_Escape);
        QVERIFY(!editor->isVisible());
        QCOMPARE(doc.currentLayer()->subLayer(sub)->name, QStringLiteral("Rough"));
    }
};

QTEST_MAIN(TestAuditV2UiIo)
#include "tst_audit_v2_uiio.moc"
