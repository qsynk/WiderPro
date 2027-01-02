// A hybrid scene: the node graph gives one picture of a 3D set with a drawn
// character on it, which "In front" hides behind what is nearer.

#include "agent/Mcp.h"
#include "core/Document.h"
#include "core/Scene.h"
#include "io/ProjectIO.h"
#include "panels/PanelRegistry.h"
#include "render/Renderer.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QtTest>

#include <memory>

using namespace wp;

class TestHybrid : public QObject {
    Q_OBJECT
    std::unique_ptr<Document> m_doc;
    std::unique_ptr<agent::McpSession> m_session;

    QString run(const QString &script)
    {
        const QJsonObject out = m_session->call("wp_do", { { "script", script } });
        const QString said = out.value("content").toArray().at(0).toObject().value("text").toString();
        if (out.value("isError").toBool())
            qWarning("%s", qPrintable(said));
        return said;
    }
    static QImage picture(const Scene &scene)
    {
        return Renderer::renderFrame(scene, 0);
    }

private slots:
    void theCharacterStandsInTheSetAndCanBeHidden()
    {
        m_doc = std::make_unique<Document>();
        AppContext ctx;
        ctx.doc = m_doc.get();
        m_session = std::make_unique<agent::McpSession>(ctx);
        run("new illustration 640x360 discard");
        QVERIFY(run("hybrid day").startsWith("ok"));
        const QImage set = picture(m_doc->scene());
        QVERIFY(run("col #ff0000\nR 400 500 200 300").startsWith("ok"));
        const QImage with = picture(m_doc->scene());
        const QPoint at(320, 235);
        QVERIFY(qRed(with.pixel(at)) > 180 && qGreen(with.pixel(at)) < 90);
        QVERIFY(set.pixel(at) != with.pixel(at));
        // With a large distance the whole set is "in front" of the character.
        int front = 0;
        for (const Node &n : m_doc->scene().nodes.nodes)
            if (n.kind == NodeKind::InFront)
                front = n.id;
        QVERIFY(front);
        QVERIFY(run(QStringLiteral("node n%1 distance=100").arg(front)).startsWith("ok"));
        const QImage hidden = picture(m_doc->scene());
        QCOMPARE(hidden.pixel(at), set.pixel(at));
        run(QStringLiteral("node n%1 distance=0").arg(front));

        QTemporaryDir dir;
        const QString path = dir.filePath("hybrid.wpro");
        QString why;
        QVERIFY2(io::saveScene(m_doc->scene(), path, &why), qPrintable(why));
        const auto read = io::loadScene(path, &why);
        QVERIFY2(read, qPrintable(why));
        QCOMPARE(picture(*read).pixel(at), with.pixel(at));

        // Weather goes in with one line, over the effects.
        const int nodes = int(m_doc->scene().nodes.nodes.size());
        QVERIFY(run("nature rain").startsWith("ok"));
        QCOMPARE(int(m_doc->scene().nodes.nodes.size()), nodes + 2);
        for (const char *mood : { "evening", "night", "comic" })
            QVERIFY(run(QStringLiteral("hybrid %1").arg(mood)).startsWith("ok"));
        m_session.reset();
    }
};

QTEST_MAIN(TestHybrid)
#include "tst_hybrid.moc"
