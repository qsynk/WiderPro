// `save PATH` for connected apps: the project gets that file and is then saved
// by itself, and a connection from the internet stays in the files folder.

#include "agent/Mcp.h"
#include "agent/Output.h"
#include "app/Preferences.h"
#include "core/Document.h"
#include "core/Scene.h"
#include "io/ProjectIO.h"
#include "panels/PanelRegistry.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QUndoStack>
#include <QtTest>

#include <memory>

using namespace wp;

class TestAgentSave : public QObject {
    Q_OBJECT
    QTemporaryDir m_mcp, m_home;
    std::unique_ptr<Document> m_doc;
    std::unique_ptr<agent::McpSession> m_session;

    QString run(const QString &script, bool *error = nullptr)
    {
        const QJsonObject out = m_session->call("wp_do", { { "script", script } });
        if (error)
            *error = out.value("isError").toBool();
        return out.value("content").toArray().at(0).toObject().value("text").toString();
    }
    bool ok(const QString &script)
    {
        bool error = false;
        const QString said = run(script, &error);
        if (error)
            qWarning("%s: %s", qPrintable(script), qPrintable(said));
        return !error;
    }

private slots:
    void init()
    {
        agent::setFilesFolder(m_mcp.path());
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

    void aPathWithSpacesIsSavedOpenedAndNotTakenFromOthers()
    {
        const QString path = m_home.path() + "/my shots/first cut.wpro";
        QVERIFY(!ok("save")); // No file yet
        QVERIFY(ok("ly+ Sky vec"));
        QVERIFY(ok("save \"" + m_home.path() + "/my shots/first cut\""));
        QVERIFY(QFile::exists(path));
        QVERIFY(!m_doc->isModified());
        QCOMPARE(m_doc->filePath(), path);
        QVERIFY(run("ly+ More vec").startsWith("ok"));
        QVERIFY(m_doc->isModified());
        QVERIFY(ok("save"));
        const int layers = m_doc->scene().findLayer(m_doc->currentLayerUid()) ? 1 : 0;
        QVERIFY(layers);
        QVERIFY(ok("new illustration 640x480 discard"));
        QVERIFY(!ok("save " + path)); // Not this project's file
        QVERIFY(ok("save " + path + " replace"));
        QString why;
        const auto read = io::loadScene(path, &why);
        QVERIFY2(read, qPrintable(why));
        QCOMPARE(read->width, 640);
    }

    void itIsSavedByItselfAfterAChange()
    {
        const QString path = m_home.path() + "/auto.wpro";
        QVERIFY(ok("save " + path));
        QVERIFY(ok("autosave on 1"));
        QVERIFY(ok("ly+ Extra vec"));
        QVERIFY(m_doc->isModified());
        QTRY_VERIFY_WITH_TIMEOUT(!m_doc->isModified(), 8000);
        QVERIFY(ok("autosave off"));
    }

    void aConnectionFromTheInternetStaysInTheFolder()
    {
        QVERIFY(ok("save " + m_home.path() + "/outside.wpro"));
        m_session->setRemote(true);
        QVERIFY(!ok("save")); // Its file is outside
        QVERIFY(!ok("save " + m_home.path() + "/other.wpro"));
        QVERIFY(!ok("save ../escape"));
        QVERIFY(!ok("open " + m_home.path() + "/outside.wpro discard"));
        QVERIFY(!ok("render " + m_home.path() + "/x.png"));
        QVERIFY(QFile::link(m_home.path(), m_mcp.path() + "/link"));
        QVERIFY(!ok("save link/through"));
        QVERIFY(!QFile::exists(m_home.path() + "/through.wpro"));
        QVERIFY(ok("save inside"));
        QVERIFY(QFile::exists(m_mcp.path() + "/inside.wpro"));
        m_session->setRemote(false);
        QVERIFY(ok("render " + m_home.path() + "/a picture.png"));
        QVERIFY(ok("render " + m_home.path() + "/a picture.png")); // Numbered
        QVERIFY(QFile::exists(m_home.path() + "/a picture.png"));
        QVERIFY(QFile::exists(m_home.path() + "/a picture-2.png"));
    }
};

QTEST_MAIN(TestAgentSave)
#include "tst_agent_save.moc"
