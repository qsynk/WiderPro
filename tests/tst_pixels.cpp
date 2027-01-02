// Packed pictures of drawings: nothing may ever be lost, and nobody may read
// an empty picture where there is one.

#include "core/Document.h"
#include "core/Pixels.h"
#include "core/ProjectSession.h"
#include "core/Scene.h"
#include "io/ProjectContainer.h"
#include "render/PixelKeeper.h"

#include <QPainter>
#include <QRandomGenerator>
#include <QTemporaryDir>
#include <QTest>
#include <QUndoStack>

#include <atomic>
#include <thread>
#include <vector>

using namespace wp;

namespace {

bool sameBits(const QImage &a, const QImage &b)
{
    if (a.size() != b.size() || a.format() != b.format())
        return false;
    for (int y = 0; y < a.height(); ++y)
        if (std::memcmp(a.constScanLine(y), b.constScanLine(y), size_t(a.width()) * 4))
            return false;
    return true;
}

QImage picture(int w, int h, int kind, int seed = 1)
{
    QImage img(w, h, QImage::Format_ARGB32_Premultiplied);
    img.fill(0);
    if (kind == 1) {
        img.fill(QColor(20, 40, 60, 200));
    } else if (kind == 2) {
        QPainter p(&img);
        p.setRenderHint(QPainter::Antialiasing);
        p.setBrush(QColor(40 * seed % 255, 120, 200, 180));
        p.drawEllipse(QRectF(w * 0.1, h * 0.2, w * 0.5, h * 0.4));
        p.drawLine(seed, 0, w - 1, h - 1);
    } else if (kind == 3) {
        QRandomGenerator random(seed);
        for (int y = 0; y < h; ++y) {
            auto *row = reinterpret_cast<quint32 *>(img.scanLine(y));
            for (int x = 0; x < w; ++x)
                row[x] = random.generate();
        }
    }
    return img;
}

bool packNow(Pixels &p)
{
    return p.adopt(Pixels::pack(p.held(), p.key()));
}

BitmapCanvas &cel(Document &doc, Uid layer, const QString &name)
{
    return doc.scene().findLayer(layer)->drawings.at(name).layer(ArtLayer::Line).bitmap;
}

// `count` cels, one a frame, each painted differently.
QStringList paintCels(Document &doc, int count)
{
    doc.setSceneSettings(640, 480, 24, count, Qt::white);
    const Uid id = doc.currentLayerUid();
    QStringList names;
    for (int f = 0; f < count; ++f) {
        names << doc.createDrawing(id, f);
        BitmapCanvas &b = cel(doc, id, names.last());
        b.ensureCovers(QRectF(-300, -200, 500, 400));
        const QSize size = b.size();
        b.setImage(picture(size.width(), size.height(), 2, f + 1));
    }
    doc.undoStack()->clear();
    doc.setCurrentFrame(0);
    return names;
}

} // namespace

class TestPixels : public QObject {
    Q_OBJECT

private slots:
    void cleanup() { Pixels::failUnpacking(false); }

    void everyBitComesBack()
    {
        const QSize sizes[] { { 1, 1 }, { 1, 300 }, { 300, 1 }, { 63, 65 }, { 517, 129 }, { 2001, 999 } };
        for (const QSize &size : sizes) {
            for (int kind = 0; kind < 4; ++kind) {
                const QImage original = picture(size.width(), size.height(), kind);
                Pixels p(original);
                const qint64 key = p.key();
                if (!packNow(p))
                    continue; // Packing gains nothing: it stays as it is
                QVERIFY(p.isPacked());
                QVERIFY(!p.isNull());
                QCOMPARE(p.size(), size);
                QCOMPARE(p.key(), key);
                QVERIFY(sameBits(p.image(), original));
                QVERIFY(!p.isPacked());
                QCOMPARE(p.key(), key);
                // Letting go again costs nothing and loses nothing.
                QVERIFY(p.release());
                QCOMPARE(p.key(), key);
                QVERIFY(sameBits(p.image(), original));
            }
        }
        Pixels none;
        QVERIFY(!packNow(none));
        QVERIFY(none.isNull() && none.image().isNull());
    }

    void copiesShareAndStayApart()
    {
        const QImage original = picture(512, 512, 2);
        Pixels a(original);
        QVERIFY(packNow(a));
        Pixels b = a;
        QVERIFY(b.isPacked());
        // Unpacked once for both.
        QCOMPARE(a.image().constBits(), b.image().constBits());
        b.edit().fill(Qt::red);
        QVERIFY(sameBits(a.image(), original));
        QVERIFY(b.key() != a.key());
        QVERIFY(!b.release()); // Edited: the packed form is not it any more
    }

    void noMemoryKeepsThePackedPicture()
    {
        const QImage original = picture(512, 300, 2);
        Pixels p(original);
        QVERIFY(packNow(p));
        Pixels::failUnpacking(true);
        QVERIFY(!p.load());
        QVERIFY(p.image().isNull());
        QImage &into = p.edit();
        QVERIFY(into.isNull());
        into = picture(4, 4, 1); // Goes nowhere
        QVERIFY(p.peek().isNull());
        QVERIFY(!p.isNull());
        QCOMPARE(p.size(), original.size());
        BitmapCanvas canvas { Pixels(p), {}, 1.0 };
        QVERIFY(!canvas.ensureCovers(QRectF(0, 0, 10, 10)));
        QVERIFY(!canvas.ensureCovers(QRectF(0, 0, 2000, 10)));
        Pixels::failUnpacking(false);
        QVERIFY(sameBits(p.image(), original));
    }

    void threadsReadWhileTheOwnerPacks()
    {
        const QImage original = picture(700, 500, 2);
        Pixels owner(original);
        QVERIFY(packNow(owner));
        std::atomic<bool> stop { false };
        std::atomic<int> wrong { 0 };
        // Copies of their own, and one that all of them read.
        const Pixels shared = owner;
        std::vector<std::thread> readers;
        for (int i = 0; i < 4; ++i)
            readers.emplace_back([&, copy = owner] {
                do {
                    const Pixels again = copy;
                    if (!sameBits(again.image(), original) || !sameBits(shared.image(), original)
                        || !sameBits(shared.peek(), original) || shared.key() != copy.key())
                        ++wrong;
                } while (!stop);
            });
        for (int i = 0; i < 400; ++i) {
            QVERIFY(sameBits(owner.image(), original));
            QVERIFY(owner.release());
            owner.packed()->letGo();
        }
        stop = true;
        for (std::thread &t : readers)
            t.join();
        QCOMPARE(wrong.load(), 0);
    }

    void farPicturesArePackedAndNearOnesStay()
    {
        Document doc;
        const QStringList names = paintCels(doc, 40);
        const Uid id = doc.currentLayerUid();
        PixelKeeper keeper(&doc);
        keeper.setLimit(0);
        const qint64 before = keeper.unpackedBytes();
        keeper.keepNow();
        QVERIFY(keeper.unpackedBytes() < before / 2);
        QVERIFY(!cel(doc, id, names[0]).pixels.isPacked());
        QVERIFY(!cel(doc, id, names[3]).pixels.isPacked());
        QVERIFY(cel(doc, id, names[20]).pixels.isPacked());
        QVERIFY(!cel(doc, id, names[20]).isNull());
        for (int f = 0; f < names.size(); ++f) {
            const BitmapCanvas &b = cel(doc, id, names[f]);
            QVERIFY(sameBits(b.image(), picture(b.width(), b.height(), 2, f + 1)));
        }
        // Going there, what comes next is unpacked before it is shown.
        keeper.keepNow();
        doc.setCurrentFrame(20);
        QTRY_VERIFY(cel(doc, id, names[25]).pixels.packed());
        QVERIFY(sameBits(cel(doc, id, names[25]).image(),
            picture(cel(doc, id, names[25]).width(), cel(doc, id, names[25]).height(), 2, 26)));
    }

    void withinTheLimitNothingIsPacked()
    {
        Document doc;
        const QStringList names = paintCels(doc, 12);
        PixelKeeper keeper(&doc);
        keeper.setLimit(qint64(1) << 30);
        keeper.keepNow();
        for (const QString &name : names)
            QVERIFY(!cel(doc, doc.currentLayerUid(), name).pixels.isPacked());
    }

    void undoAndRedoOverPackedPictures()
    {
        Document doc;
        const QStringList names = paintCels(doc, 24);
        const Uid id = doc.currentLayerUid();
        PixelKeeper keeper(&doc);
        keeper.setLimit(0);
        const auto now = [&](int f) { return cel(doc, id, names[f]).pixels.peek(); };
        const QImage first = now(15);
        keeper.keepNow();
        Drawing d = doc.scene().findLayer(id)->drawings.at(names[15]);
        {
            QPainter p(&d.layer(ArtLayer::Line).bitmap.edit());
            p.fillRect(40, 30, 100, 80, Qt::red);
        }
        doc.setDrawing(id, d, "Paint");
        const QImage second = now(15);
        QVERIFY(!sameBits(first, second));
        // A new drawing whose whole picture the step keeps.
        const QImage gone = now(16);
        doc.deleteDrawing(id, names[16]);
        keeper.keepNow();
        doc.undoStack()->undo();
        keeper.keepNow();
        QVERIFY(sameBits(now(16), gone));
        doc.undoStack()->undo();
        keeper.keepNow();
        QVERIFY(sameBits(now(15), first));
        doc.undoStack()->redo();
        keeper.keepNow();
        QVERIFY(sameBits(now(15), second));
        doc.undoStack()->redo();
        keeper.keepNow();
        doc.undoStack()->undo();
        QVERIFY(sameBits(now(16), gone));
    }

    void undoWithoutMemoryLosesNothing()
    {
        Document doc;
        const QStringList names = paintCels(doc, 24);
        const Uid id = doc.currentLayerUid();
        Drawing d = doc.scene().findLayer(id)->drawings.at(names[15]);
        d.layer(ArtLayer::Line).bitmap.edit().fill(Qt::red);
        doc.setDrawing(id, d, "Paint");
        const QImage painted = cel(doc, id, names[15]).image();
        PixelKeeper keeper(&doc);
        keeper.setLimit(0);
        keeper.keepNow();
        Pixels::failUnpacking(true);
        doc.undoStack()->undo();
        Pixels::failUnpacking(false);
        QVERIFY(sameBits(cel(doc, id, names[15]).image(), painted));
    }

    void projectPutAsideIsPacked()
    {
        Document doc;
        const QStringList names = paintCels(doc, 24);
        const Uid id = doc.currentLayerUid();
        const QImage before = cel(doc, id, names[15]).image();
        Drawing d = doc.scene().findLayer(id)->drawings.at(names[15]);
        d.layer(ArtLayer::Line).bitmap.edit().fill(Qt::red);
        doc.setDrawing(id, d, "Paint");
        QVector<QImage> pictures;
        for (const QString &name : names)
            pictures << cel(doc, id, name).image().copy();

        std::unique_ptr<ProjectSession> aside = doc.openBeside(Scene::createDefault(), QString());
        PixelKeeper keeper(&doc);
        keeper.setLimit(0);
        const qint64 unseen = keeper.unpackedBytes();
        keeper.setOthers([&] {
            QVector<ProjectSession *> others;
            if (aside)
                others << aside.get();
            return others;
        });
        const qint64 held = keeper.unpackedBytes();
        QVERIFY(held > unseen);
        keeper.keepNow();
        QVERIFY(keeper.unpackedBytes() < held / 10);

        auto front = doc.exchange(std::move(aside));
        for (int i = 0; i < names.size(); ++i)
            QVERIFY(sameBits(cel(doc, id, names[i]).image(), pictures[i]));
        keeper.keepNow();
        doc.undoStack()->undo();
        QVERIFY(sameBits(cel(doc, id, names[15]).image(), before));
        doc.undoStack()->redo();
        QVERIFY(sameBits(cel(doc, id, names[15]).image(), pictures[15]));
    }

    void closingAProjectWhilePackingIsSafe()
    {
        Document doc;
        paintCels(doc, 24);
        std::unique_ptr<ProjectSession> aside = doc.openBeside(Scene::createDefault(), QString());
        PixelKeeper keeper(&doc);
        keeper.setLimit(0);
        keeper.setOthers([&] {
            QVector<ProjectSession *> others;
            if (aside)
                others << aside.get();
            return others;
        });
        // A round in the background, and the project is closed before it is done.
        QVERIFY(QMetaObject::invokeMethod(&keeper, "round"));
        aside.reset();
        keeper.keepNow();
        QCOMPARE(keeper.unpackedBytes(), qint64(0));
    }

    void savingWhilePacked()
    {
        Document doc;
        const QStringList names = paintCels(doc, 40);
        PixelKeeper keeper(&doc);
        keeper.setLimit(0);
        keeper.keepNow();
        const qint64 held = keeper.unpackedBytes();
        QTemporaryDir dir;
        const QString path = dir.filePath("packed.wpro");
        QString error;
        io::SaveCache cache;
        QVERIFY2(io::saveProject(doc.scene(), path, { &cache, false }, &error), qPrintable(error));
        // The drawings stayed packed.
        QCOMPARE(keeper.unpackedBytes(), held);
        // Saved again, nothing is unpacked or encoded anew.
        io::SaveStats stats;
        io::SaveOptions again { &cache, false };
        again.stats = &stats;
        QVERIFY(io::saveProject(doc.scene(), path, again, &error));
        QCOMPARE(stats.encoded, 1); // The list of layers
        const auto loaded = io::loadProject(path, nullptr, nullptr, &error);
        QVERIFY2(loaded != nullptr, qPrintable(error));
        const Layer *layer = loaded->drawingLayers().first();
        for (int f = 0; f < names.size(); ++f) {
            const BitmapCanvas &b = layer->drawings.at(names[f]).layer(ArtLayer::Line).bitmap;
            QVERIFY(sameBits(b.image(), picture(b.width(), b.height(), 2, f + 1)));
        }
    }
};

QTEST_MAIN(TestPixels)
#include "tst_pixels.moc"
