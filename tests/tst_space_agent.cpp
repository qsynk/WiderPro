// 3D for connected apps: short lines that do what a person does with the 3D
// tool, and short answers.

#include "agent/Mcp.h"
#include "agent/Output.h"
#include "app/space/SpaceDoc.h"
#include "core/Document.h"
#include "core/Scene.h"
#include "panels/PanelRegistry.h"

#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QUndoStack>
#include <QtTest>

#include <memory>

using namespace wp;

class TestSpaceAgent : public QObject {
    Q_OBJECT
    std::unique_ptr<Document> m_doc;
    std::unique_ptr<agent::McpSession> m_session;

    QString call(const QString &tool, const QJsonObject &args, bool *error = nullptr)
    {
        const QJsonObject out = m_session->call(tool, args);
        if (error)
            *error = out.value("isError").toBool();
        return out.value("content").toArray().at(0).toObject().value("text").toString();
    }
    QString run(const QString &script, bool *error = nullptr)
    {
        return call("wp_do", { { "script", script } }, error);
    }
    QString get(const QString &what) { return call("wp_get", { { "what", what } }); }

private slots:
    void init()
    {
        m_doc = std::make_unique<Document>();
        AppContext ctx;
        ctx.doc = m_doc.get();
        m_session = std::make_unique<agent::McpSession>(ctx);
    }
    void cleanup()
    {
        m_session.reset();
        m_doc.reset();
    }

    void aFigureIsPlacedPosedAndSeenInAFewWords()
    {
        const Uid drawing = m_doc->currentLayerUid();
        bool error = false;
        QElapsedTimer clock;
        clock.start();
        const QString script = "3d add mannequin\n3d pose sit\n3d grab Mannequin rightHand -0.4 1.2 0.2\n3d look 30 10";
        const QString said = run(script, &error);
        const qint64 took = clock.elapsed();
        QVERIFY2(!error, qPrintable(said));
        qInfo("script of %d characters, answer %d, %lld ms", int(script.size()), int(said.size()), took);
        QVERIFY(said.size() < 80);
        // The drawing layer is still the current one.
        QCOMPARE(m_doc->currentLayerUid(), drawing);
        const QString scene = get("3d"), figure = get("3d Mannequin");
        qInfo("wp_get 3d %d characters, of the figure %d", int(scene.size()), int(figure.size()));
        QVERIFY2(scene.contains("\"Mannequin\" figure") && scene.contains("cam az 30 el 10"), qPrintable(scene));
        QVERIFY(figure.contains("rightHand -0.4,1.2,0.2") || figure.contains("rightHand -0.3"));
        QVERIFY(scene.size() < 300 && figure.size() < 700);
        QVERIFY(get("3d poses").contains("walk"));
        // One script, one step.
        m_doc->undoStack()->undo();
        QCOMPARE(get("3d"), QStringLiteral("no 3D layer"));
    }

    // A scene leaves the program as a file in the folder the user chose, and
    // comes back with its bones.
    void aFigureIsExportedAndReadAgain()
    {
        QTemporaryDir folder;
        agent::setFilesFolder(folder.path());
        bool error = false;
        run("3d add mannequin\n3d pose wave", &error);
        const QString said = run("3d export doll.glb", &error);
        QVERIFY2(!error && said.contains("doll.glb"), qPrintable(said));
        QVERIFY(QFileInfo(folder.filePath("doll.glb")).size() > 10000);
        run("3d export ../away.glb", &error);
        QVERIFY(error);
        auto again = Scene3D::create();
        QByteArray report;
        QString why;
        QVERIFY2(again->importModel(folder.filePath("doll.glb"), {}, &report, &why), qPrintable(why));
        QVERIFY(!report.contains("\"bones\":0"));
        agent::setFilesFolder({});
    }

    void shapesAreModelledAndLookedAfter()
    {
        bool error = false;
        const QString said = run("3d add cube\n3d sel mode f\n3d sel facing up\n3d ext 0.5\n3d mat Material color=#88aacc steps=3\n"
                                 "3d line width=4\n3d lt 2 az=60 el=30\n3d env ground=1\n3d add sphere at 2 0.5 0\n3d mod + sub 1",
            &error);
        const QString scene = get("3d");
        QVERIFY2(!error, qPrintable(said + scene));
        const QString cube = get("3d Cube");
        QVERIFY2(cube.contains("faces 10"), qPrintable(cube));
        QVERIFY(get("3d Sphere").contains("mod 0 sub"));
        QVERIFY(run("3d ext up", &error).size() < 120 && error);
        run("3d add cone\n3d pose nonsense", &error);
        QVERIFY(error);
        // The failed script left nothing behind.
        QVERIFY(!get("3d").contains("Cone"));
        QVERIFY(call("wp_help", { { "topic", "3d" } }).size() < 1500);
    }

    void aViewBecomesADrawingWithOneLine()
    {
        bool error = false;
        QElapsedTimer clock;
        clock.start();
        const QString said = run("3d add cube\n3d guides\n3d draw", &error);
        qInfo("add, guides, draw: %d characters back, %lld ms", int(said.size()), clock.elapsed());
        QVERIFY2(!error, qPrintable(said));
        QCOMPARE(m_doc->currentLayer()->name, QStringLiteral("3D lines"));
        QCOMPARE(m_doc->scene().guides.size(), 1);
        // The 3D layer is hidden now; its camera still gives guides.
        m_doc->undoStack()->clear();
        QVERIFY2(!run("3d guides", &error).isEmpty() && !error, "guides after draw");
    }

    void posesAreKeyedAtTheFrameOfTheScript()
    {
        m_doc->setProjectKind(ProjectKind::Animation);
        m_doc->setSceneSettings(1920, 1080, 24, 48, Qt::white);
        bool error = false;
        const QString said = run("3d add mannequin\n3d key\nfr 13\n3d pose sit", &error);
        QVERIFY2(!error, qPrintable(said));
        const Layer *solid = m_doc->layer(space::activeLayer(*m_doc));
        QCOMPARE(space::keyFrames(*solid), (QList<int> { 0, 12 }));
    }

    void aModelFileIsReadFromTheFolder()
    {
        QTemporaryDir folder;
        agent::setFilesFolder(folder.path());
        QFile file(folder.filePath("tri.obj"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n");
        file.close();
        bool error = false;
        const QString said = run("3d load tri.obj", &error);
        QVERIFY2(!error && said.startsWith("ok tri.obj"), qPrintable(said));
        QVERIFY(get("3d").contains("tri"));
        run("3d load ../outside.obj", &error);
        QVERIFY(error);
        agent::setFilesFolder({});
    }
};

QTEST_MAIN(TestSpaceAgent)
#include "tst_space_agent.moc"
