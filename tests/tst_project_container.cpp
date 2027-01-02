// The project file: everything comes back, unchanged drawings are taken over,
// changed ones are never missed, and a failed or damaged save costs nothing.

#include "LargeProject.h"
#include "core/DrawingHistory.h"
#include "core/Document.h"
#include "io/ProjectContainer.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonDocument>
#include <QProcess>
#include <QTemporaryDir>
#include <QScopeGuard>
#include <QtTest>

#ifdef Q_OS_UNIX
#include <csignal>
#include <sys/resource.h>
#endif

using namespace wp;

namespace {

QImage speckle(int w, int h, quint32 seed)
{
    QImage img(w, h, QImage::Format_ARGB32_Premultiplied);
    QRandomGenerator random(seed);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const int a = random.bounded(256);
            img.setPixel(x, y, qRgba(random.bounded(a + 1), random.bounded(a + 1), a / 2, a));
        }
    return img;
}

// A small project that uses many of the things a file has to keep.
std::unique_ptr<Scene> varied()
{
    auto scene = wptest::largeProject({ 3, 4, 120, 7, 24, 320, 240 });
    scene->name = QStringLiteral("Varied \u00e9\u00e8");
    scene->colourModel = { speckle(30, 20, 1), QStringLiteral("model") };
    scene->timesheet.memos.insert(3, QStringLiteral("memo"));
    scene->cut.title = QStringLiteral("title");
    Guide guide = Guide::create(Guide::Type::SymmetryRotation);
    scene->guides.append(guide);
    Layer *top = scene->drawingLayers().first();
    top->mask = LayerMask {};
    top->mask->art.bitmap.setImage(speckle(40, 30, 2));
    LayerEffect blur = LayerEffect::create(LayerEffect::Type::Blur);
    blur.mask = LayerMask {};
    blur.mask->art.bitmap.setImage(speckle(16, 16, 3));
    top->effects.append(blur);
    Drawing &d = top->drawings.begin()->second;
    d.mark = DrawingMark::Key;
    d.retake = true;
    d.retakeRound = 2;
    d.pivot = { 3.25, -4.5 };
    d.references.append({ "ref", speckle(12, 12, 4), .5, true });
    SubLayerDef sub;
    sub.uid = 77;
    sub.name = "rough";
    top->subLayers.append(sub);
    d.subArt[77].bitmap.setImage(speckle(20, 8, 5));
    d.subArt[77].bitmap.origin = { -10.5, 2 };
    d.layer(ArtLayer::Line).bitmap.setImage(speckle(64, 48, 6));
    d.layer(ArtLayer::Line).bitmap.scale = 2;
    VectorStroke &s = d.layer(ArtLayer::Line).strokes.first();
    s.modifiers.boil = 2;
    s.closed = true;
    s.smooth = false;
    s.opacity = .5f;
    s.points[0].tiltX = 12.5f;
    FillRegion &f = d.layer(ArtLayer::Colour).fills.isEmpty()
        ? d.layer(ArtLayer::Colour).fills.emplace_back()
        : d.layer(ArtLayer::Colour).fills.first();
    f.uid = newUid();
    f.path.addEllipse(QPointF(1, 2), 30, 20);
    f.gradient.stops = { { 0, Qt::red }, { 1, Qt::blue } };
    f.textSource = QJsonObject { { "text", "a" } };
    auto other = wptest::largeProject({ 1, 2, 10, 4, 12, 320, 240 });
    other->timelineName = "Second";
    scene->otherTimelines.emplace("Second", std::move(other));
    return scene;
}

QByteArray json(const Scene &s)
{
    return QJsonDocument(io::sceneToJson(s)).toJson(QJsonDocument::Indented);
}

QByteArray fileBytes(const QString &path)
{
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

void putBytes(const QString &path, const QByteArray &bytes)
{
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly));
    QCOMPARE(f.write(bytes), qint64(bytes.size()));
}

} // namespace

class TestProjectContainer : public QObject {
    Q_OBJECT

    QTemporaryDir m_dir;
    QString path(const char *name) { return m_dir.filePath(QString::fromLatin1(name)); }

    // Saves with the cache, and the file must hold exactly the scene.
    io::SaveStats saveAndCompare(const Scene &scene, io::SaveCache &cache, const QString &file)
    {
        io::SaveStats stats;
        QString error;
        if (!io::saveProject(scene, file, { &cache, false, &stats }, &error))
            qWarning() << error;
        const auto back = io::loadScene(file, &error);
        [&] {
            QVERIFY2(back, qPrintable(error));
            const auto a = json(*back).split('\n'), b = json(scene).split('\n');
            for (int i = 0; i < std::min(a.size(), b.size()); ++i)
                if (a[i] != b[i]) {
                    qWarning() << "line" << i << a[i - 3] << a[i - 2] << a[i - 1] << a[i] << "expected" << b[i];
                    break;
                }
            QCOMPARE(a.size(), b.size());
            QVERIFY(a == b);
        }();
        return stats;
    }

private slots:
    void everythingComesBack()
    {
        const auto scene = varied();
        io::SaveCache cache;
        saveAndCompare(*scene, cache, path("all.wpro"));
        QVERIFY(io::isProjectContainer(path("all.wpro")));
    }

    void olderFilesStillOpen()
    {
        const auto scene = varied();
        QString error;
        QVERIFY2(io::saveSceneText(*scene, path("old.wpro"), &error), qPrintable(error));
        QVERIFY(!io::isProjectContainer(path("old.wpro")));
        const auto old = io::loadScene(path("old.wpro"), &error);
        QVERIFY2(old, qPrintable(error));
        io::SaveCache cache;
        saveAndCompare(*old, cache, path("old.wpro"));
    }

    void anOpenedProjectIsSavedWithoutEncodingAgain()
    {
        io::SaveCache cache;
        saveAndCompare(*varied(), cache, path("open.wpro"));
        QString error;
        QStringList missing;
        io::SaveCache opened;
        auto scene = io::loadProject(path("open.wpro"), &opened, &missing, &error);
        QVERIFY2(scene, qPrintable(error));
        QVERIFY(missing.isEmpty());
        const auto stats = saveAndCompare(*scene, opened, path("open.wpro"));
        QCOMPARE(stats.encoded, 1); // The project around the drawings
        QCOMPARE(stats.copied, 12 + 2 + 3);
    }

    // Every way a drawing can change, on the same cache, through undo and redo.
    void noChangeIsMissed()
    {
        // What is counted here are the drawings, not their earlier states.
        const qint64 kept = DrawingHistory::limit();
        DrawingHistory::setLimit(0);
        const auto back = qScopeGuard([kept] { DrawingHistory::setLimit(kept); });
        Document doc;
        doc.resetScene(varied());
        io::SaveCache cache;
        const QString file = path("change.wpro");
        const auto save = [&] {
            const auto copy = doc.scene().snapshot();
            return saveAndCompare(*copy, cache, file).encoded;
        };
        save();
        QCOMPARE(save(), 1);
        const Uid uid = doc.scene().drawingLayers().first()->uid;
        const auto layer = [&] { return doc.layer(uid); };
        const QString name = layer()->drawings.begin()->first;
        const auto edit = [&](const std::function<void(Drawing &)> &fn) {
            Drawing d = *layer()->findDrawing(name);
            fn(d);
            doc.setDrawing(uid, d, "edit");
            QCOMPARE(save(), 2);
            doc.undoStack()->undo();
            save();
            doc.undoStack()->redo();
            save();
        };
        edit([](Drawing &d) { d.layer(ArtLayer::Line).strokes[1].width = 9; });
        edit([](Drawing &d) { d.layer(ArtLayer::Line).strokes[1].points[2].pos.rx() += 1; });
        edit([](Drawing &d) { d.layer(ArtLayer::Line).strokes.removeLast(); });
        edit([](Drawing &d) { d.layer(ArtLayer::Line).bitmap.edit().setPixel(1, 1, 0xff00ff00); });
        edit([](Drawing &d) { d.layer(ArtLayer::Line).bitmap.origin.rx() += 3; });
        edit([](Drawing &d) { d.subArt[77].bitmap.edit().fill(Qt::red); });
        edit([](Drawing &d) { d.mark = DrawingMark::Breakdown; });
        edit([](Drawing &d) { d.pivot.ry() += 1; });
        edit([](Drawing &d) { d.references[0].opacity = .9; });
        edit([](Drawing &d) { d.layer(ArtLayer::Colour).fills[0].gradient.radial = true; });
        edit([](Drawing &d) {
            for (ArtContent &a : d.art)
                a.clear(); // A cleared canvas
        });
        // Painting straight into the bitmap of the live scene, after a snapshot.
        layer()->findDrawing(name)->layer(ArtLayer::Line).bitmap.setImage(speckle(9, 9, 11));
        save();
        {
            const auto held = doc.scene().snapshot();
            QPainter p(&layer()->findDrawing(name)->layer(ArtLayer::Line).bitmap.edit());
            p.fillRect(0, 0, 4, 4, Qt::black);
        }
        QCOMPARE(save(), 2);
        doc.renameDrawing(uid, name, "renamed");
        QCOMPARE(save(), 1); // Same artwork under a new name
        doc.setCurrentLayer(uid);
        doc.duplicateLayer(uid);
        QCOMPARE(save(), 1);
        doc.createDrawing(uid, 20, true);
        save();
        doc.removeLayer(uid);
        save();
        doc.undoStack()->undo();
        save();
    }

    // The autosave beside a project and the project itself share the cache.
    void theFileCanBeReplacedOrRemovedBetweenSaves()
    {
        const auto scene = varied();
        io::SaveCache cache;
        saveAndCompare(*scene, cache, path("a.wpro"));
        QCOMPARE(saveAndCompare(*scene, cache, path("a.autosave")).encoded, 1);
        QVERIFY(QFile::remove(path("a.autosave")));
        QCOMPARE(saveAndCompare(*scene, cache, path("a.wpro")).encoded, 1);
        // Something else wrote that file: nothing stale is taken from it.
        saveAndCompare(*wptest::largeProject({ 2, 3, 60, 9, 12, 320, 240 }), *std::make_unique<io::SaveCache>(),
            path("a.wpro"));
        saveAndCompare(*scene, cache, path("a.wpro"));
    }

    void cancelLeavesTheOldFile()
    {
        const QString file = path("cancel.wpro");
        io::SaveCache cache;
        saveAndCompare(*varied(), cache, file);
        const QByteArray before = fileBytes(file);
        const auto scene = wptest::largeProject({ 2, 30, 600, 9, 60, 320, 240 });
        const int files = int(QDir(m_dir.path()).entryList(QDir::Files | QDir::Hidden).size());
        for (int stop : { 0, 5, 59, 61 }) {
            int asked = 0;
            QString error;
            QVERIFY(!io::saveProject(
                *scene, file, { &cache }, &error, [&](double) { return asked++ < stop; }));
            QVERIFY(!error.isEmpty());
            QCOMPARE(fileBytes(file), before);
        }
        QCOMPARE(int(QDir(m_dir.path()).entryList(QDir::Files | QDir::Hidden).size()), files);
    }

    void aFullDiskLeavesTheOldFile()
    {
#ifdef Q_OS_UNIX
        const QString file = path("full.wpro");
        io::SaveCache cache;
        saveAndCompare(*varied(), cache, file);
        const QByteArray before = fileBytes(file);
        const auto scene = wptest::largeProject({ 2, 30, 3000, 40, 60, 320, 240 });
        rlimit old {};
        QCOMPARE(getrlimit(RLIMIT_FSIZE, &old), 0);
        std::signal(SIGXFSZ, SIG_IGN);
        rlimit small = old;
        small.rlim_cur = 200 * 1024; // Nothing larger than this can be written
        QCOMPARE(setrlimit(RLIMIT_FSIZE, &small), 0);
        QString error;
        const bool saved = io::saveProject(*scene, file, { &cache }, &error);
        setrlimit(RLIMIT_FSIZE, &old);
        QVERIFY(!saved);
        QVERIFY2(error.contains("disk"), qPrintable(error));
        QCOMPARE(fileBytes(file), before);
        QVERIFY(QDir(m_dir.path()).entryList({ "*wptmp*" }, QDir::Files | QDir::Hidden).isEmpty());
#else
        QSKIP("needs a file size limit");
#endif
    }

    void killedWhileSaving()
    {
        const QString file = path("killed.wpro");
        const auto scene = varied();
        io::SaveCache cache;
        saveAndCompare(*scene, cache, file);
        QProcess child;
        auto environment = QProcessEnvironment::systemEnvironment();
        environment.insert("WP_SAVE_FOREVER", file);
        child.setProcessEnvironment(environment);
        for (int wait : { 60, 140, 230 }) {
            child.start(QCoreApplication::applicationFilePath(), QStringList());
            QVERIFY(child.waitForStarted());
            QVERIFY(child.waitForReadyRead(20000)); // It has begun
            QTest::qWait(wait);
            child.kill();
            QVERIFY(child.waitForFinished());
            QString error;
            const auto back = io::loadScene(file, &error);
            QVERIFY2(back, qPrintable(error));
            QVERIFY(back->drawingLayers().size() == 3 || back->drawingLayers().size() == 4);
        }
    }

    void oneDamagedDrawingDoesNotLoseTheRest()
    {
        const auto scene = wptest::largeProject({ 1, 3, 30, 7, 12, 320, 240 });
        const QString file = path("damaged.wpro");
        QString error;
        QVERIFY(io::saveScene(*scene, file, &error));
        QByteArray bytes = fileBytes(file);
        bytes[20] = char(bytes[20] ^ 0x5a); // Inside the first drawing
        putBytes(file, bytes);
        QStringList missing;
        const auto back = io::loadProject(file, nullptr, &missing, &error);
        QVERIFY2(back, qPrintable(error));
        QCOMPARE(missing.size(), 1);
        QVERIFY2(missing.first().contains("Layer 1") && missing.first().contains("1"),
            qPrintable(missing.first()));
        const Layer *l = back->drawingLayers().first();
        QCOMPARE(l->drawings.size(), size_t(3));
        QVERIFY(l->findDrawing("1")->isEmpty());
        QVERIFY(!l->findDrawing("2")->isEmpty());
        QCOMPARE(l->exposure, scene->drawingLayers().first()->exposure);
        // Without a place to report it, a damaged file is not opened.
        QVERIFY(!io::loadScene(file, &error));
        QVERIFY(error.contains("damaged"));
        // Cut short: nothing to open, and no crash.
        putBytes(file, bytes.left(bytes.size() - 10));
        QVERIFY(!io::loadScene(file, &error));
    }
};

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    const QString endless = qEnvironmentVariable("WP_SAVE_FOREVER");
    if (!endless.isEmpty()) {
        const auto larger = wptest::largeProject({ 4, 40, 8000, 24, 80, 320, 240 });
        std::puts("saving");
        std::fflush(stdout);
        for (;;)
            io::saveScene(*larger, endless);
    }
    TestProjectContainer test;
    return QTest::qExec(&test, argc, argv);
}

#include "tst_project_container.moc"
