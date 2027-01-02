#include "agent/Mcp.h"
#include "app/Preferences.h"
#include "comic/Tone.h"
#include "core/Document.h"
#include "core/Scene.h"
#include "io/ProjectIO.h"
#include "panels/library/LibraryPanel.h"
#include "panels/library/Materials.h"
#include "panels/reference/ReferencePanel.h"

#include <QDir>
#include <QImage>
#include <QJsonArray>
#include <QJsonObject>
#include <QListWidget>
#include <QMainWindow>
#include <QMimeData>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QUrl>

using namespace wp;

namespace {

void picture(const QString &file)
{
    QImage img(60, 40, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::red);
    img.save(file);
}

QString reply(agent::McpSession &session, const QString &line)
{
    return session.call("wp_do", { { "script", line } })["content"].toArray().first().toObject()["text"].toString();
}

} // namespace

class TestMaterials : public QObject {
    Q_OBJECT
private slots:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        QCoreApplication::setOrganizationName("widerpro-test");
        QCoreApplication::setApplicationName("tst_materials");
        QSettings().clear();
    }
    void init()
    {
        m_dir = std::make_unique<QTemporaryDir>();
        Preferences::instance()->setLibraryFolder(m_dir->path());
    }

    void keepsTagsFindsAndUses()
    {
        Document doc;
        doc.resetScene(Scene::createDefault());
        const QString root = m_dir->path();
        QString error;
        const QString palette = library::keepMaterial(doc, "palette", root, &error);
        QVERIFY2(!palette.isEmpty(), qPrintable(error));
        comic::Tone tone;
        tone.lpi = 40;
        comic::addToneLayer(doc, tone);
        const QString kept = library::keepMaterial(doc, "tone", root, &error);
        QVERIFY2(!kept.isEmpty(), qPrintable(error));
        picture(QDir(root).filePath("brick.png"));
        library::setTags(root, QDir(root).filePath("brick.png"), { "wall", " stone ", "Wall" });
        QCOMPARE(library::tags(root, QDir(root).filePath("brick.png")), (QStringList { "wall", "stone" }));

        LibraryPanel panel(&doc);
        panel.resize(280, 500);
        panel.show();
        panel.showTab("computer");
        QVERIFY(panel.names().contains("brick"));
        panel.showGroup("tones");
        QCOMPARE(panel.names().size(), 1);
        panel.showGroup("pictures");
        QCOMPARE(panel.names(), QStringList { "brick" });
        panel.showGroup({});

        // A tone makes a tone layer, a picture a picture layer.
        const int layers = int(doc.scene().layersInOrder().size());
        library::Entry e { library::Entry::Kind::Tone, "t", kept, 0, {}, 0 };
        QVERIFY(library::put(doc, e, nullptr, &error));
        QVERIFY(comic::toneOf(*doc.currentLayer()));
        e = { library::Entry::Kind::Picture, "brick", QDir(root).filePath("brick.png"), 0, {}, 0 };
        const QPointF at(100, 50);
        QVERIFY(library::put(doc, e, &at, &error));
        QCOMPARE(int(doc.scene().layersInOrder().size()), layers + 2);

        // Dragged to the canvas, a tone is ours, a picture the canvas' own.
        QMimeData mime;
        mime.setUrls({ QUrl::fromLocalFile(kept) });
        QVERIFY(library::takesDrag(&mime));
        mime.setUrls({ QUrl::fromLocalFile(QDir(root).filePath("brick.png")) });
        QVERIFY(!library::takesDrag(&mime));

        // A palette that the project has already is not added twice.
        e = { library::Entry::Kind::Palette, "p", palette, 0, {}, 0 };
        const auto before = doc.scene().palettes.palettes.size();
        QVERIFY(!library::use(doc, e, nullptr, &error));
        Document other;
        other.resetScene(Scene::createDefault());
        QVERIFY2(library::use(other, e, nullptr, &error), qPrintable(error));
        QCOMPARE(doc.scene().palettes.palettes.size(), before);
        QCOMPARE(other.scene().palettes.palettes.size(), size_t(2));
    }

    void importsAFolderAndSharesOneFile()
    {
        QTemporaryDir from, out;
        QDir(from.path()).mkpath("set/deep");
        picture(from.filePath("set/a.png"));
        picture(from.filePath("set/deep/b.jpg"));
        QFile other(from.filePath("set/notes.txt"));
        QVERIFY(other.open(QIODevice::WriteOnly));
        other.close();
        const QString root = m_dir->path();
        QCOMPARE(library::importFolder(from.filePath("set"), root), 2);
        QVERIFY(QFileInfo::exists(root + "/set/deep/b.jpg"));
        QVERIFY(!QFileInfo::exists(root + "/set/notes.txt"));
        library::setTags(root, root + "/set/a.png", { "sky" });

        QString error;
        const QString pack = out.filePath("mine.wpmat");
        QCOMPARE(library::exportPack(root, root + "/set", pack, &error), 2);
        QTemporaryDir elsewhere;
        QCOMPARE(library::importPack(elsewhere.path(), pack, elsewhere.path(), &error), 2);
        QVERIFY(QFileInfo::exists(elsewhere.path() + "/mine/deep/b.jpg"));
        QCOMPARE(library::tags(elsewhere.path(), elsewhere.path() + "/mine/a.png"), QStringList { "sky" });
    }

    void connectedAppsUseTheLibrary()
    {
        const QString root = m_dir->path();
        picture(root + "/red brick.png");
        Document doc;
        doc.resetScene(Scene::createDefault());
        agent::McpSession session(AppContext { &doc });
        session.call("wp_get", { { "what", "scene" } });
        QVERIFY(reply(session, "material tag \"red brick\" wall").startsWith("ok"));
        const QString list = reply(session, "material list find=wall");
        QVERIFY2(list.contains("pictures \"red brick.png\" #wall"), qPrintable(list));
        QVERIFY(reply(session, "material favourite \"red brick\" on").startsWith("ok"));
        const int layers = int(doc.scene().layersInOrder().size());
        const QString used = reply(session, "material use \"red brick\" 500 500");
        QVERIFY2(used.startsWith("ok"), qPrintable(used));
        QCOMPARE(int(doc.scene().layersInOrder().size()), layers + 1);
        QVERIFY(reply(session, "material keep palette").startsWith("ok"));
        QVERIFY(reply(session, "material use ../x").startsWith("no material"));
    }

    void leafsThroughReferencePictures()
    {
        const QString root = m_dir->path();
        QDir(root).mkpath("poses");
        for (const char *name : { "p1.png", "p2.png", "p10.png" })
            picture(root + "/poses/" + name);
        Document doc;
        QMainWindow window;
        auto *panel = new ReferencePanel(AppContext { &doc }, &window);
        window.setCentralWidget(panel);
        window.show();
        agent::McpSession session(AppContext { &doc, nullptr, nullptr, nullptr, &window });
        session.call("wp_get", { { "what", "scene" } });
        QVERIFY2(reply(session, "reference add poses").startsWith("ok 3 added"), "add");
        QCOMPARE(panel->current(), 0);
        QTest::keyClick(panel->findChild<QListWidget *>(), Qt::Key_Left); // Around the end
        QCOMPARE(panel->current(), 2);
        QVERIFY(panel->path(2).endsWith("p10.png"));
        QVERIFY(reply(session, "reference next").startsWith("ok 1 of 3"));
        QVERIFY(reply(session, "reference remove").startsWith("ok 1 of 2"));
        QVERIFY(reply(session, "reference list").startsWith("1* p2.png"));
        QVERIFY(reply(session, "reference add ../..").startsWith("reference add"));
    }

private:
    std::unique_ptr<QTemporaryDir> m_dir;
};

QTEST_MAIN(TestMaterials)
#include "tst_materials.moc"
